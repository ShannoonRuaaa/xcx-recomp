# Simulated online: hooks

Every place simulated online touches the game's code, for game version 2.0.0. Addresses are offsets in `main`. The
patches live in `recomp/patches-upd.txt`.

## How a redirect works

A redirected function's word at the site becomes

```
adrp x16, <patch page>; ldr x16, [x16, #slot]; br x16
```

and at boot the slot gets the synthetic address of a host function (`hostfn_register`). The host function does the
work and returns straight to the game function's caller (x30 is untouched by `br`). A code patch's replacement may end
in a `br` for this (`recomp/patches.py`). A host function that answers an Online option first asks the owner table
(`sim_owns`, [coop.md](coop.md)); an option that isn't ours gets the game's offline answer. The functions for options
this build doesn't serve (Play with Friends and the private squads) give those offline answers in every mode.

Two sites share entry points with the native UI hook catalog of jmars125/xcx-recomp#419-#422. They sit on the second
instruction, after the game's frame push, so a checked entry hook at the function start runs first; the host function
pops the frame itself. `tests/sim_online_hooks_test.py` checks that our sites and the catalog never overlap.

## Patch set

| Set | Switch | On when |
|---|---|---|
| `sim_online` | `XCX_SIM_ONLINE` | any Online option is ours (Online mode Simulated or Hybrid) |
| `squad_local` | `XCX_SQUAD_TASKS_PATCH` | in a simulated squad while squad tasks are ours (turned on at the join, off at the leave) |

## The session test (not a patch set)

The game's session test, main+0x45e710 ("is a play session up?"), has an entry hook owned by the host runtime
(`recomp/session_test.py`, `runtime/session_answers.c`), not a patch. It answers only while a co-op add-on's session is
on, from the rows its owners register. See [coop.md](coop.md), "The answer table for the game's online checks".

## `sim_online`: the online manager and the screens that ask it

| Site | What the game does there | What we do (host function, `runtime/sim_online.c`) |
|---|---|---|
| 0xc8880 | "is the online manager up?" (the online page waits on it): its call to the manager | yes when there is a manager (inline, in place of the call) |
| 0x4e3ae8 | "logged in?" (network, client library, a game session) | yes while ours (`sim_logged_in`, second instruction) |
| 0x4de270 | Quick Assignment's matchmaking request | join our squad (`sim_quick_assignment`) |
| 0x4dd310, 0x4dd3b8 | "connected?", "connected as the same user?" | yes while in a squad, ours or an add-on's (`sim_connected`, `sim_user_ok`, [coop.md](coop.md#the-session-who-holds-the-squad)); the one exception is 0x4dd310's caller returning to 0x1197c8, the barracks' room check, which always hears no |
| 0x4dee90 | Accept and Recruit's recruiting request from server matchmaking data | branch to the function's own "not connected" path (no server data to read) |
| 0x4ef090, 0x4f69d4, 0x4f7210 | open a named session; its ready check; its per-frame update | a stand-in session; not ready; nothing to do |
| 0x4dd3f8 | the squad session's seconds left (drives disband warnings) | a week while in a squad, ours or an add-on's, so it never disbands while you play |
| 0x4dfc7c, 0x4deba0 | Play with Friends' join request; joining a session | the game's offline answers: the request times out, the join fails (`sim_join_friend`, `sim_join_session`) |
| 0x4de770 | Create Private Squad's request | a request that fails (`sim_create_private`) |
| 0x4dd368 | the squad's passcode | none (`sim_squad_passcode`) |
| 0x4de9b0 | Play in Private Squad's join by passcode | a request that fails (`sim_join_passcode`) |

Answering "connected" yes needs the objects behind it: a feature that opens a session after login reads the session
object login would have made, so the stand-in sessions above come with the yes. The squad cards that reach Nintendo's
library get answers of their own for the same reason, even while simulated online has nobody to put in those squads.

## `squad_local`: squad tasks without a server

| Site | What the game does there | What we do |
|---|---|---|
| 0x17c748 | the task manager's "task live" check (a task set and a squad session held) | yes whenever a task is set |
| 0x17d8b0 | the panel's time left gives up without the server's time | use 0 as "now" (we keep the start and end relative to now) |
| 0x17db70, 0x17de2c | the kill and pickup handlers stop without a valid session | always count |
| 0x17c5f0 | the slot counter stops without a valid session | always count |

The task itself is started by `runtime/squad_local.c`, which builds the document the server would have sent and
hands it to the game's own apply function ([squad-tasks.md](squad-tasks.md)).

## Our wording

`runtime/sim_text.c` builds, in memory at start, a copy of the game's text file in which a few rows of the online
tutorials and messages are our own sentences (keyed by table and row id): the squad is simulated on this computer and
nothing is uploaded. Nothing of the game's text is shipped. Each line has a text in each of the game's nine
languages, and the copy is made from the file of the language the game runs in.
`runtime/romfs_mods.c` serves that copy in place of the game's (or a text mod's) file.
