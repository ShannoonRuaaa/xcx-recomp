# Simulated online and co-op

Simulated online and co-op serve two kinds of players. Simulated online is for someone playing alone who wants Mira to
feel lived in. Co-op is for people who want to play together. One setting, **Online mode**, gives each player the
experience they want, and the two can share one session (Hybrid): the Quick Assignment squad simulated while friends and
private squads are real players. This page is for the author of a co-op add-on and anyone else building real-player
online for the recomp: how the two plug in side by side, which files belong to whom, and how to check that they never
collide.

## The four modes

One row in the F1 menu, **Game > Online > Online mode**, also set by the online prompt at a save's load
([settings.md](settings.md)). From Off, a change applies at once, in the world too, and at the title screen every
change does. In the world in Simulated, Co-op or Hybrid the game holds itself logged in through that mode, squad or
not, so a change waits for the title screen ("Applies at the title screen" under the row): a squad is never half one
mode and half the other. The online prompt at a load comes before that load connects, so its choice applies there.
Once the game has used one of simulated online's stand-in sessions, a change that turns simulated online off (to Off,
or to Co-op with an add-on that serves all of its options) applies at the next start ("Applies at the next start").

| Mode | What the player gets |
|---|---|
| Off (default) | the game's online as shipped (it can't connect offline) |
| Simulated | the Online options simulated online answers, served by it |
| Co-op | the options the co-op add-on registered served by it, the rest simulated online's where it answers them, else the game's |
| Hybrid | the options the add-on registered served by it, Connect to Server, Quick Assignment and the squad's records simulated, the rest the game's |

In Co-op and Hybrid the connect entry of the Online menu can be chosen before the story allows it. The entry hook in
`recomp/native_ui.py` answers the story question of the entry's enabled check with yes, from that one call site and
only while the Online mode in force is Co-op or Hybrid. In Off and Simulated, and in Co-op or Hybrid without an add-on
(`online_mode()` is Simulated then), the game keeps its story gate. Nothing is written to the save. That also opens
the `connect` option, which is simulated online's in Hybrid, and in Co-op while the add-on doesn't serve it.

In Co-op the squad screen opens with the cursor on the first card the add-on serves with a handler (Play with Friends,
else Create Private Squad, else Play in Private Squad), so Confirm goes straight to the add-on: Create Private Squad
with the built-in one. Without such a card, and in every other mode, it opens on the first card as the game's
does (`rt_native_ui_first_card` in `runtime/native_ui_adapter.c`, called from the screen's constructor; set `coop_card`
in [hooks.md](hooks.md)).

To pick a mode for testing:

- `xcx.ini`, section `[game]`: `online_mode = off | simulated | coop | hybrid` (unset or another value: Off,
  with a log line for another value).
- or the environment variable `XCX_ONLINE_MODE` with the same values, which wins over `xcx.ini`.

Co-op and Hybrid need a co-op add-on to be present: it says so with `online_addon_register` ("The registration call"
below). Until one has registered, `online_coop_available()` (`runtime/online_route.c`) returns 0, and both modes fall
back to Simulated with this log line:
`sim online: online mode coop needs the co-op add-on, which is not present: simulated`. The F1 row lists all four
values; Co-op and Hybrid show "Coming soon" under the value while no add-on has registered.

A mod that isn't for co-op ([mod-catalog-cards.md](../mod-catalog-cards.md#a-mod-that-isnt-for-co-op)) closes both modes to a real session while it runs:
`online_kept_out(mode)` (`runtime/online_route.c`) is the one place that decides it, for a mode. The row shows the two modes gray with the reason, and
so does the question at a load. The
native cards (Create Private Squad, Play in Private Squad, Play with Friends) aren't passed to the add-on: the game's window says "A mod that isn't for
co-op is on. Turn it off; some need a restart too.", before a passcode is asked. An add-on that starts a session in any other way must ask
`online_kept_out(ONLINE_COOP)` first, as the built-in one does where its rooms begin. The other way round, such a mod doesn't start while there is a
room: `mod_room_on()` counts a card's wait and the time between `online_ext_session(1)` and `online_ext_session(0)`. A room begun without a card
counts from `online_ext_session(1)` on, so ask `online_kept_out` once more right after that call. The rest of the mode goes on as set.

At every start the log prints the mode in effect and who serves each option, for example:

```text
sim online: online mode simulated: connect=sim quick=sim friends=game create=game passcode=game members=sim ...
```

## The routing table

The mode fills one table that routes each Online option to `game` (the shipped offline answer), `sim` (simulated
online) or `ext` (an add-on such as co-op). The code calls it the owner table (`online_route_apply`, `online_owner` in
`runtime/online_route.c`, called at start and on each change of the mode by `online_owners_init` in `runtime/sim_online.c`; `sim_owns` in
`runtime/sim_online.c`; the options `OPT_*` in `runtime/host.h`).

`ext` in the Co-op and Hybrid columns means: when the add-on registered that option. An option it didn't register
goes to `sim` if simulated online serves it, else to `game`, in both. So in Co-op Connect to Server and the cards the
add-on doesn't build yet still work, and each moves to the add-on once it registers it. The one difference is the
squad: Hybrid keeps Connect to Server, Quick Assignment and the squad's records simulated even when the add-on
registers them, Co-op hands them over.

| Option | What it covers | Off | Simulated | Co-op | Hybrid |
|---|---|---|---|---|---|
| `connect` | Connect to Server, the "logged in" answer | game | sim | ext, else sim | sim |
| `quick` | card 1, Quick Assignment | game | sim | ext, else sim | sim |
| `friends` | card 2, Play with Friends | game | game | ext | ext |
| `create` | card 3, Create Private Squad | game | game | ext | ext |
| `passcode` | card 4, Play in Private Squad | game | game | ext | ext |
| `members` | the squad's records in the Player List | game | sim | ext, else sim | sim |
| `tasks` | squad tasks, their counts and rewards | game | sim | ext, else sim | sim, or ext when the add-on serves it |
| `social`, `feed`, `nemesis`, `scout` | following, the notices, Global Nemesis, the Scout Console | game | game | ext | ext |

Simulated online answers `connect`, `quick`, `members` and `tasks` so far (the list `answered` in
`runtime/online_route.c`).
An option it doesn't answer stays `game` in Simulated, Co-op and Hybrid unless the add-on registered it; each later part
of simulated online adds its options to that list.

- **Each of our answers checks first.** A host function that answers an option starts with `sim_owns(option)`. When the
  option is routed elsewhere it gives the game's own offline answer: a request that fails, a reply that times out, a
  "no". So a hook on the screens above it (the layer jmars125/xcx-recomp#419-#422 work at) sees the game behave as
  shipped and can step in. Three sites serve no single option and apply while the patch set is on, whoever holds the
  squad: "is the online manager up?", Accept and Recruit's not-connected path, and the stand-in sessions a feature opens
  once it is connected. - **The patch set follows the table.** The `sim_online` patch set is on only while some option
  is routed to `sim`, so in Off, and in Co-op with an add-on that serves all four of simulated online's options, the
  game's online code runs exactly as shipped. - **Testing a single option.**
  The test key `XCX_ONLINE_OWNERS` (environment only, not read from `xcx.ini`) overrides options one by one, as
  `option:route` pairs: `XCX_ONLINE_OWNERS=quick:game,friends:ext`. An option set to `sim` that simulated online doesn't
  answer still ends up `game`.

## The session: who holds the squad

`online_session()` answers whether the player is in a squad, and whose: `SESSION_NONE`, `SESSION_SIM` (joined through
an option simulated online serves) or `SESSION_EXT` (an add-on's session). An add-on says its session began or ended
with `online_ext_session(1)` / `online_ext_session(0)`; the log shows `sim online: external session began` and
`... ended`. A simulated squad lasts until you go back to the title or load a save from the menu; an add-on's session
ends when it says so.

Both can be on at once (Co-op or Hybrid: Quick Assignment, then the add-on's squad), and `online_session()` then reports the
simulated one: `SESSION_SIM`. So an add-on asks `online_ext_on()` for "is my session on" (1 from
`online_ext_session(1)` to `online_ext_session(0)`), and doesn't test for `SESSION_EXT`.

Three of the game's answers read `online_session()` (`rt_sim_connected`, `sim_user_ok`, `sim_squad_seconds_left` in
`runtime/sim_online.c`): the online manager's "connected" and "same user" queries and the squad's time left. They say
yes for either side's squad, so in Co-op and Hybrid the game sees "in a squad" whichever side holds it, and doesn't post "squad
will be disbanded" notices to an add-on's squad.

The game asks "connected" (`main+0x4dd310`) of two objects of its online manager (`mgr = *(*(main+0x1e0cc48) + 0x78)`):
the squad (`*(mgr+0xce0)`) and the co-op room (`*(mgr+0xcf0)`, the 4-player play session). Being in a squad doesn't
open a room, so `rt_sim_connected` answers yes for the squad (and, logged once, for any object that is neither).
The room hears the game's own answer, which is no while no room is open. While an add-on's session is on or held
(`session_answers_on`), or in Online mode Co-op, the room hears what the squad hears (yes while in a squad). In a
two-game run in Online mode Co-op (jmars125/xcx-recomp#707) only the two callers below asked about the room; what
its other callers (`main+0x45ea58`, `main+0x167a78`) need there is not traced yet. The log names each object, caller and
answer once: `sim online: connected? the room from main+0x45ea6c: the game's answer`.

The callers in `room_no_callers` (`runtime/sim_online.c`) hear no in every squad, an add-on's too, whatever room is open. One is the barracks' room
check, the per-frame update at `main+0x1197ac` of a global state object (its call returns to `main+0x1197c8`). A yes
there sets the object's online bits, and with them set the BLADE Barracks shows the room's defaults instead of the
player's own room, and changes made at the Customization Center's console don't show. The other is the Mode condition
of the game's condition sets (`FLD_GameCondition` type 12, checked in `main+0xc89f0`; its call returns to
`main+0xc8e40`). A yes there hides the mission objects that ask for "not connected", such as the Skell wreckage of the
normal mission Data Miner. With a real room open, the game's own answer to both callers is yes, on the host and on the
joiner (measured in the same run; the barracks and the mission objects themselves were not looked at), so both keep the
no in Co-op mode too. Any other caller that turns out to need a no there gets its own row in `room_no_callers`.
`rt_sim_connected` matches both callers by their return address; "same user" and the time left have no such exceptions.
While the patch set is off (Off, or Co-op with an add-on serving all four of simulated online's options) the game's own
code answers these callers like any other, so with a room open they are expected to hear yes (not measured).

**The add-on's side of the contract.** Call `online_ext_session(1)` when your session starts (once players can see each
other, after a pending `join`) and `online_ext_session(0)` when it ends, whichever way it ends. `online_ext_on()` then
says whether your session is on, whatever `online_session()` reports (it reports a simulated squad first, which in
Co-op and Hybrid can last until the title). Gate your own hooks on `online_ext_on()`, not on `online_session() == SESSION_EXT`.

While simulated online's patch set is on (Simulated, Hybrid, and Co-op unless the add-on serves all four options
it answers: Connect to Server, Quick Assignment, the Player List, squad tasks), it answers two of the game's online questions in place of the
game's own code, so a provider of yours is not asked them:

| Question | Where | Our answer while your session is on |
|---|---|---|
| "Connected?" | `main+0x4dd310` (`rt_sim_connected`, an entry hook) | yes, except to the barracks' room check (the caller returning to `main+0x1197c8`) and the Mode condition (returning to `main+0xc8e40`), which always hear no ("The session: who holds the squad" above). The function also feeds `main+0x45ea58` (through the one-line wrapper `main+0x4dfacc`), "connected, and the online object's 64-bit field at `+0x92b0` is non-zero", which five places ask (`main+0x1576e0`, `0x1579f8`, `0x163360`, `0x395ad8`, `0x92906c`). That field is not ours: your session has to make it non-zero. |
| "Logged in?" | `main+0x4e3ae4`, our patch on its second instruction `main+0x4e3ae8` (`sim_logged_in`) | yes, with or without your session, while Connect to Server is simulated online's (the routing table above). |

While the patch set is off the game's own code asks your provider.

## The answer table for the game's online checks

The game asks a few online questions before it shares something with the other players of a play session. The first
one this table answers is the session test, `main+0x45e710`, "is a session up?". Offline the answer is no. About 68
places ask, and each decides for itself what "up" changes: send an event to the other players instead of acting here,
skip growth the session would hand out, and so on. An add-on that runs the game's own play session makes the answer
"up" everywhere, which is not what every caller should get. More than one add-on may want to steer it, and simulated
online needs a few answers of its own. So there is one table, owned by the host runtime, that every owner adds rows
to, rather than one hook per owner fighting over the function. A row names the check (the main offset of the function
the game asks) and the caller, so the game's other checks of the same kind ("connected?", "logged in?") fit the same
table, the same clash rules and the same log once something hooks them.

- **The hook.** An entry hook at `main+0x45e710` (`recomp/session_test.py`, in `recomp/hook_checks.py` `MODULES`, so
  a code patch on that instruction is refused). While `online_ext_on()` is false it returns at once: the game answers
  as shipped. While it is true, the call's answer comes from the table (`runtime/session_answers.c`). This is the only
  hook on the function: an add-on adds rows and never hooks it itself. An add-on whose room can end before the game's
  own play session has ended calls `session_answers_hold(1)` when it starts that session and `session_answers_hold(0)`
  when it is over; the rows answer until then. With no add-on's session on, the hook costs two
  function calls and one flag read per call.
- **Other checks.** A hook on another check asks the table the same way, at its entry: `session_answer_call(c, check)`
  gives `SESSION_UP`, `SESSION_DOWN`, or `SESSION_KEEP` for the game's own answer (always while no add-on's session is
  on), and logs each caller once per owner and answer it gets. The session test's hook is its first user; this is also
  the call the screen hooks of the later pieces can make for their checks (`main+0xc8960`, `main+0xc8908`,
  `main+0x4e3ae4`), so their per-caller answers and the session test's share one table and one log. No
  rows for those checks come with this: they come with the hooks that ask.
- **Rows.** An owner registers once by name and adds rows, each keyed by the check and by the caller's return address as
  an offset in `main`, with an answer: `SESSION_UP`, `SESSION_DOWN` or `SESSION_KEEP` (the game's own answer, which with
  your session on is your provider's):

  ```c
  int me = session_answer_owner("my co-op");             // the same id for the same name; up to 8 owners
  session_answer_row(me, SESSION_TEST_CHECK, 0x123456, SESSION_DOWN, NULL, 0, "why, for the log");
  ```

  A row can have a `when(c, site)` test; while it says no, the row is skipped. It gets the call's registers and stack
  as the hook sees them (the caller's arguments in `c->x[0..7]`, its stack at `c->sp`), so a row can answer for some
  calls from a caller and not others. Rows are added, never removed (up to 256, for all checks together): to switch a
  row off, give it a `when()`. Registering works at any time and from any thread. The table keeps pointers, so the
  owner's name, each row's `why` and its `when()` must stay valid for the whole run (string literals, static data). A
  refused row (no such owner, an answer that is not up, down or keep, a check that is 0 or not 4-aligned, a site that is
  not 4-aligned, a full table) returns 0 and the log says why.
- **Which row answers.** The first row that applies to the check and caller: rows marked `SESSION_ROW_OWN_CALLS`
  first, then the others, each group in registration order. No row: the game's own answer. An own-calls row is one
  whose `when()` is true only while its owner's own call into the game runs, so it can't take anyone else's calls.
  When a later row for the same check and caller gives a different answer, the first still answers and the log says
  so once: `session answers: main+0x45e710 from main+0x...: A answers up, B would answer down; A's row comes first`.
  Rows that agree don't clash, rows for another check never do, and an own-calls row that answers is the only row
  asked.
- **The caller is `x30` at the entry.** Callers that reach a check through a tail call (`b`, not `bl`) pass on their
  own caller's return address: for the session test the functions at `main+0x4dfad4` and `main+0x17f588` do (their
  `b` at `0x4dfad8` and `0x17f5c4`), so the keys for them are their callers' return addresses. `main+0x17f588` is
  reached only through a function pointer, so its callers show in the log below, not in a search for calls. It also
  asks the test itself with a `bl` (key `0x17f5ac`) and returns the opposite of that answer.
- **The log.** Each check and caller is logged once per owner and answer it gets while a session is on
  (`session answers: main+0x45e710 from main+0x... gets up (who)`), so a row that answers only now and then shows when
  it does. When `online_ext_session(1)` comes, the whole table is logged and the per-caller notes start over, so each
  session's run shows which callers came up and who answered. Call it from your own thread: the table can be a few
  hundred lines.

The native screen hooks use the table: while an add-on's session is on in Online mode Co-op or Hybrid with an add-on
owning a card, hook 7 (`main+0xc8960`, "in an online squad?", outside the details screen) and hook 10
(`main+0xc8908`, "online state ready?") ask it. The owner `native ui` has one row per named caller: the enabled checks
of four rows of the main menu's Online submenu (`main+0x838360`, `0x838440`, `0x838448`, `0x838558`, `0x838560`,
`0x838640`, `0x838648`), each answering yes, each with its reason in the log. Hook 7's yes replaces a tail call to
`main+0x4dd310`, so only callers that read no online object have a row; no other caller gets a yes. Simulated online's
own rows (offline growth, its own buffs' follow-ups) come with the features that need them, and an add-on's rows with
the add-on. A deny list and an allow list both fit: rows for the callers you name, and the game's
answer (your provider's) for the rest; or rows that answer up for the callers you name and down for the others you know
of.

## Held party entries: who may write which party entry

The game's party is four 8-byte entries at game data `+0x1b5dc` (`{kind, id}`: kind 1 your avatar, 2 a story
character, 3 a hired avatar whose id is its hire slot). A held entry belongs to the add-on whose session is on. No
other code of ours puts a member there or writes it to the save's party list while it is held; keeping the game's own
party changes (the party menu, the story) off held entries is the holder's job. Which entries to hold, and who stands in
each, is the add-on's choice: this layer does not know which entry is the local player, how many players a room has, or
what a held entry shows (`runtime/party_slots.c`):

```c
int party_slot_hold(unsigned mask);   // hold exactly the entries in mask (bits 0-3); a later call replaces the set;
                                      // 0 = a bit above 3 (nothing changes)
void party_slot_release(void);        // no entry held (the session ended)
int party_slot_reserved(int slot);    // entry slot is held
unsigned party_slots_reserved(void);  // the held set, bit s for entry s
int party_slot_listen(void (*fn)(int slot, int reserved));   // told of each entry held (1) or freed (0);
                                                             // 0 = no room (4 listeners at most)
```

- Hold before your session starts, and again whenever your set changes. `party_slot_hold` replaces the whole set:
  entries that left it are announced free (0) first, lowest first, then entries that joined it are announced held (1).
  Entries in both sets are not announced. Listeners hear a change before the call returns, with the set already
  updated.
- Holding claims an entry; it does not empty it. A listener that had put someone in an entry (a simulated hire) takes
  them back when it hears 1. Any other occupant (a story character) is the holder's to retire through the game, which
  takes time, and to restore after `party_slot_release`, when listeners hear 0 for every entry.
- A save write must skip held entries (check `party_slot_reserved`), so a body that exists only for the session never
  reaches the save.
- Listeners run on the thread that made the change (for the release at the title, the thread that reads the
  controller). One change and its listener calls finish before the next change starts, so listeners hear changes in
  order. A listener must not hold or release entries itself, and it must stay valid for the whole run.
- Held entries end with the world: the first controller read after the game goes back to the title releases them all,
  so hold them again for the next world once the title shows. Entries held from then on, before a save loads, stay held
  into the world.

## Wording

Our wording applies only to what simulated online serves (`runtime/sim_text.c`), in all nine of the game's languages.
While simulated online's patch set is off, the game's own online wording stays everywhere (but for the load's prompt).
In Simulated, Co-op and Hybrid, a line follows who serves the cards it talks about:

- **Lines about a squad being simulated** (the squad screen's "your squad and its members are simulated, nothing is
  uploaded" message, and the "simulated on this system, no internet connection is needed" lines in Intro to Squads and
  on the Online Mode and Offline Mode page) speak for the four ways into a squad (`card_options`). While an add-on
  serves any of them, the message keeps the game's words, and the two tutorial lines change to their hybrid lines:
  Quick Assignment's squad is simulated on this system, other ways to join a squad come from the co-op add-on
  (written only while Quick Assignment is simulated online's, as it always is in Hybrid and in Co-op until the add-on
  serves it).
- **"Squads need online mode"** (it points to Connect to Server) follows `connect`.
- **A card's own line, or a squad tasks line** (Quick Assignment's description; the Intro to Squads line about the
  squad's tasks and rewards; Squad Tasks pages 1 and 3) is written only while that card or squad tasks are simulated
  online's (`card_ours`).
- The Intro to Squads title is always ours.

A card routed to co-op never says "simulated", and no line says "no internet connection is needed" while an add-on
serves a squad. The load's online prompt has rows of its own, ours in every mode ([settings.md](settings.md)). The log line at start
says how many lines were left as the game has them; a change of the mode in the run points the rows at the wording it
wants.

## The registration call

A co-op add-on tells simulated online it is present, and which options it serves, with one call at start
(`runtime/online_route.c`, declared in `runtime/host.h`):

```c
typedef struct {
    unsigned size;                                     // sizeof(OnlineAddon) as the add-on built it, so the struct can grow
    const char *name;                                  // for the log and the Online mode row
    unsigned options;                                  // 1u << OPT_* for each Online option served
    int  (*create)(char *passcode, int passcode_cap);  // Create Private Squad: 1 = created, passcode filled in
    int  (*join)(const char *passcode);                // the join card: 1 = joined, 0 = failed, 2 = pending; "" when the session is already up
    int  (*friends)(void);                             // Play with Friends: 1 = session started
    void (*leave)(void);                               // the player left the add-on's squad
    const char *credit;                                // who built it, for the F1 menu: GitHub names joined by "|"
    unsigned flags;                                    // ONLINE_ADDON_DETAILS: the add-on has a details screen
    void (*start)(void);                               // the Start button of the details screen
} OnlineAddon;

int  online_addon_register(const OnlineAddon *addon);  // at start, before the Online mode applies; 1 = accepted
const OnlineAddon *online_addon(void);                 // the registered add-on, for #420's card hooks; NULL without one
void online_ext_session(int on);                       // the add-on's squad began (1) or ended (0)
int  online_session(void);                             // SESSION_NONE / SESSION_SIM / SESSION_EXT, a simulated squad first
int  online_ext_on(void);                              // 1 while the add-on's squad is on: what the add-on gates on
```

What it does:

1. **When.** The Online mode is first applied in `sim_online_init` (`rt_boot`), and again when it changes in the run.
   An add-on registers before the first: from
   its mod's load (`main` starts the mods and waits for them before `rt_boot`; a timed run with `--seconds` or `--shot`
   starts no mods) or from native code before `rt_boot`.
   A call after the mode applied is logged (`online: <name> registered after the Online mode applied: ignored`) and
   returns 0.
2. **What is kept.** A copy of the struct, read up to `size`: an add-on built with a shorter struct gets the fields it
   lacks as zero (NULL handlers), one built with a longer struct (a later version) is read up to the fields this build
   knows. `size` must cover `options`, or the call is refused. A field is read only when `size` covers it: `flags` and
   `start` come after `leave`, so an add-on built without them has no details screen. `flags` bits this build doesn't
   have are left out with a log line, and `start` without `ONLINE_ADDON_DETAILS` is dropped. `name` is kept as a pointer, so it must outlive the run.
   Option bits this build doesn't have are left out, with a log line. So are Play with Friends, Create Private Squad
   and Play in Private Squad when their handler (`friends`, `create`, `join`) is NULL: the card hooks would have
   nothing to call, so such an option stays with the mode's other owner, and the log says which bits went. One add-on
   at a time: a second call is logged and returns 0. `credit`, when set, is the credit the F1 menu shows for Online
   mode's Co-op (and the co-op part of Hybrid) in place of the row file's: the add-on's authors name themselves, as
   GitHub names joined by `|`, the lead first ([runtime/cfg_rows/README.md](../../runtime/cfg_rows/README.md),
   "Credits"). It is copied (under 128 bytes; a longer one is logged and not used); a `size` that doesn't cover all of
   `credit` gives none.
3. **Then.** `online_coop_available()` says yes, so Co-op and Hybrid apply. The table routes to `ext` only the options
   the add-on registered, and only in Co-op and Hybrid; in Simulated and Off the add-on serves nothing. The log line at
   start shows the routes, and `online: add-on <name> registered, serving friends create passcode` shows what it
   registered.
4. **The handlers.** The squad screen's card hooks (#420) read `online_addon()` and call `create`, `join` or `friends`
   for a card routed to `ext`; the hooks and the Lua side are #420's. `leave` is called when a pending create or join
   times out (below); the details screen's Leave button calls it too; nothing calls it when the player leaves the squad any other way yet. `create` is given a
   buffer for the squad's passcode, `passcode_cap` bytes long (the buffer's size, not a player count: the party size
   stays the add-on's own). `join` gets the passcode the player typed in the recomp's own text entry (1 to
   `ONLINE_ADDON_PASSCODE_MAX` = 64 letters, digits or hyphens), or `""` while the add-on's session is already up (`online_ext_on()`, Online mode
   Co-op or Hybrid): that is no passcode, so the add-on must not look it up as one; it answers 1 (the player is in that session) or 0. `create`'s buffer holds the same length and is shown by the details screen
   when the add-on has one. `create` answers 1 (created), 0 (failed) or 2 (pending: still setting up), and `join` 1 (joined),
   0 (failed) or 2 (pending: still connecting to the host). After a 2, the add-on answers with
   `online_addon_report(wait, ok, text)` (`runtime/host.h`; `wait` is the number `online_addon_wait()` returns inside
   `create` or `join`, and `text` is the optional words of a failure window) and shows its own toast with
   `online_addon_toast(text)`. The report is what ends the wait, and each wait takes one answer: a report with wait 0,
   with a wait that is closed, or a second one for the same wait, is refused. `online_ext_session(1)` is separate: it tells the game the
   squad is up, and an add-on that only calls it gets the failure window after 20 seconds. A pending answer that does not
   come ends after 20 seconds as a failure, and the card hooks then call `leave` once, so the add-on drops the attempt
   and does not host a squad the game called failed. While a pending answer is awaited the squad screen shows the game's
   own busy window, and it closes when the wait ends: by the answer, the timeout or the player leaving the screen. Two cases leave
   it up: a forced return to the title that skips the squad hooks, and a restart of the mods (it stays up until the 20 seconds
   are over). Only the card hooks call the handlers, so the routing doesn't change with this.

## Who works on which files

So the two never step on each other:

| Area | Files | Who changes it |
|---|---|---|
| Simulated online | `runtime/sim_online.c`, `runtime/sim_text.c`, `docs/sim-online/` | simulated online |
| Its patch set | `recomp/patches-upd.txt`, set `sim_online` | simulated online |
| The routing table | `runtime/online_route.c` (the table, `online_addon_register`, `online_addon`, `online_coop_available`), `runtime/sim_online.c` (`online_owners_init`, `online_session`, `online_ext_session`, `online_ext_on`), the `OnlineAddon` struct and the `OPT_*` / `OWN_*` / `SESSION_*` enums in `runtime/host.h` | shared: changed together |
| The overlap check | `tests/sim_online_hooks_test.py` | simulated online; reads co-op's catalog |
| Native screen hooks (#419-#422) | their pull requests' files | co-op |
| Co-op's add-on | `runtime/coop_addon.c` ([addon.md](addon.md)) and the layers under it, `runtime/coop_*.c` | co-op |

Before changing the other side's files, ask first. That goes for:
- adding an option to the table (both sides read the enum);
- a new patch site near the online manager or the squad screen;
- text rows either side writes over in memory;
- anything in the shared row above.

A short note in the pull request or the discussion is enough.

## The overlap check with the native screen hooks

The native screen hooks (#419, extended by #420-#422) add checked entry hooks: their generator stops when a code patch
sits on a hooked function's first instruction or on one of the instruction words it checks. Simulated online patches
some of the same functions, so its sites sit inside them: the hook at the entry runs first, and our patch answers only
when the hook doesn't. Two sites are there for this: the squad screen's idle "online available?" (its call to the
manager, main+0xc8880) and the online manager's "logged in" (one instruction in, after the frame push, main+0x4e3ae8).
The connect entry's story check is not one of them: simulated online patches nothing at it.

`tests/sim_online_hooks_test.py` keeps it that way. It checks the union of two lists: the hook catalog in
`recomp/native_ui.py` when that file is in the tree, and a built-in list, the hook entries and checked words as #142 had
them. The built-in list stays until every hook of the later pieces is in `native_ui.py`, so the sites of hooks that are
not in the tree yet stay guarded. It fails when a `sim_online` site is a hooked entry or a checked word of either list.

It also checks the text rows, one owner per row. The card hooks (#420, `runtime/message_text.h`) borrow four rows of the
game's text in memory: the main message table (`0xD4EE20D2`) rows `0x12ea`-`0x12ec`, and the notice table
(`0x65CE551F`) row `0x23e`; the details screen (#421) borrows a fifth, main table row `0x12f1`. Simulated online rewrites a few rows (`runtime/sim_text.c`: its own wording, and the load prompt's message and
choices). The test fails when a
`sim_text.c` line lands on a borrowed row. `sim_text.c` keys rows by their id hash and the card hooks by row id, so the
test records the id of each of our lines (in `ROW_IDS`, read once from the game's English text file); a line it has no
id for fails until its id is added. No game files needed:

```text
python tests/sim_online_hooks_test.py
```

## Limits

- `social`, `feed`, `nemesis` and `scout` are routed in the table, but simulated online doesn't serve them
  yet; in Hybrid an add-on that registers one of them gets it.
- `online_ext_session` changes the game's "connected", "same user" and time-left answers only while the patch set is
  on (Hybrid, and Co-op while simulated online serves one of its options). Otherwise the game's own code answers them.
