# The co-op provider: the game's own play session in a co-op room

When the built-in co-op add-on ([addon.md](addon.md)) is in a room, the game runs its own play session with the other
members: the one it opens for an online mission, on a network backend of ours in place of the online service's. The
game's session, packet builder, reliable channel and shared clock are the game's own code. This is the first piece of
step 4b of jmars125/xcx-recomp#396.

**What a room shares.** The session itself, with each member as a station in it. The members' characters
([players.md](players.md)) and the owner's enemies ([enemies.md](enemies.md)) are built on it. Without a room, or with
`coop_addon = 0`, nothing here runs.

## The parts

| File | What it does |
|---|---|
| `runtime/coop_game.c` | the adapter: the room on one side, the game's online controller on the other; decides when a session starts and ends |
| `runtime/coop_start.c` | starts and ends the session through the game's own functions |
| `runtime/coop_provider.c` | the backend object the session talks to: stations, packets out and in, its state |
| `runtime/coop_topic.c` | the service behind the session's messages |
| `runtime/coop_players.c` | the members' characters in each other's world ([players.md](players.md)) |
| `runtime/coop_guest.c` | reading the game's memory, calling its functions, objects the game shares ownership of |
| `recomp/coop_hooks.py` | the sites in the game's code, checked against the 2.0.0 build |

The provider knows stations, not peer ids. Station 1 is the room's creator, who is the host of the game's session. It
does not read the game's packets, and no size here is smaller than the game's: a packet may have 1,400 bytes
(`COOP_TP_PACKET`), and the game is told how many packets each station takes in a pass (`coop_addon_budget`).

## Start and end

Each member tells every other one, four times a second, whether its player stands in the world, whether its session
is up and whether its player rides its Skell (the last for [players.md](players.md), "Riding").

1. The creator starts the session once its own player has stood in the world for two seconds and another member's
   world is up.
2. Another member starts its own once its player has stood for two seconds and the creator's session is up.
3. A member is shown to the game as a station once both sessions are up. Packets that come from it earlier wait, in
   order, up to a bound.

| What ends it | What follows |
|---|---|
| a member leaves or is lost | its player leaves the world and its station is removed; the session goes on for the others |
| the room ends, or the player leaves it | the session is closed with the game's own close |
| the player goes back to the title | this game leaves the room, with the toast of a room that ended |
| the game does not build the session, or it is not up within 30 seconds | this game leaves the room, with the toast; the reason is in the log |
| the game closes the session by itself | the same |

After a close the game may still hold parts of the session for a moment. They are freed when it lets go of them, and
until then every hook goes on answering for the session, however long that takes: the game may end it as late as at the
title. After ten seconds a log line says so, and a new room is left with the toast until the old session is gone.

A play session sends only into the room it was begun for. It still says goodbye while it closes, and in a room that
started again another player may be at that station: their new session would take the old packet and never complete.

Messages the game cannot take yet, from a member it has not been shown, wait in memory: up to 512 for each station, so
one station cannot use up another's place. Of a repeated session message only the latest waits.

## The session messages

Beside its packets, the game's session has one message topic on the online service's messaging, with three settings of
the session in it, and the session is not ready without it. `coop_topic.c` answers the topic's three functions for our
session only, on the thread of the online controller, where the game subscribes and publishes. A value the game
publishes goes to each member, again every 250 ms until that member has answered, and a member that comes later gets the
value as it is then.

## The sites

| Site | What the game does there | What we do |
|---|---|---|
| 0x45fd80 | the online controller's update calls its session step | the call, then `rt_coop_controller_update` |
| 0x3bb5f0, 0x3bbe90 | build a session around the library's backend, as host or joining | the same building steps around ours |
| 0x4df2a0 | the online service's configuration | an answer during our own start |
| 0x3b5fbc | "is the network there?" | yes for our session |
| 0x820ec | which station a record about another game's character goes to, looked up by player number | the call, then `rt_coop_record_station`: the station whose character stands in that party entry ([enemies.md](enemies.md)) |
| 0x1017e50, 0x1017ce0, 0xbef940 | a messaging topic's allocator, subscribe and publish | answered for our topic |
| 0x43ebbc | the step after a player's object was read | the player gets its party entry; left out until the entry is ready |
| 0x44663c, 0x446664 | a station left: its character and Skell are looked up by party entry, to be removed | the lookup gets a number without an entry |
| 0x446e78 | the session is over: a part of the world is told | left out when there is no world, after a return to the title |
| 0x6984c, 0x698a8 | a battle's end asks for the Battle Spoils window, then waits for it and lets the enemies go | let go right after the first ([enemies.md](enemies.md), "While someone takes their spoils") |
| 0x79c8b4, 0x79f26c | the window pauses the enemies too, until it closes | left out |
| 0x79f238 | the window's closing clears the list of spoils | those that came while it was open are kept first |
| 0x40a58c | a battle's end asks for the window when the list has spoils | the kept ones go into the list before |
| 0x4568d0 | queues a record for the other games | left out for an online mission's own state |
| 0x128bc0 | a fast travel to a skip travel id | noted when the map asks for it (the call at 0x562bcc), for the others to make too ([world.md](world.md)) |
| 0x38fdc8 | a lift platform's update | the platform follows the other games' platforms of its lift ([world.md](world.md), "Lifts") |
| 0x383e40 | a placement's spawning update | held on a game that joined while the session is up, so its waiting spawns stay queued; a boss's spawner runs once the owner's copy of its enemy is near ([enemies.md](enemies.md)) |
| 0x384c60 | an enemy's spawn | from a placement: a network enemy on the owner's game; a joined game's boss is answered with the owner's copy ([enemies.md](enemies.md), "Bosses") |
| 0x3835a4 | a spawner is asked for its enemies | the owner's own script asks for a boss that was placed for another game: its end counts in the owner's quest too ([enemies.md](enemies.md), "Bosses") |
| 0x383cd0 | a spawner's condition method | "passes" on the owner's game for a spawner it asked for another game's boss, while that request stands ([enemies.md](enemies.md), "Bosses") |
| 0xfcc90, 0x384f70 | an enemy body's factory, and a placement's set-up of the body it spawned | noted, so that an enemy from before the session can get its object |
| 0x43b77c | the step after an enemy's object was read | the owner's enemy is noted, to be built as a copy |

While the session is up, the game's session test (main+0x45e710) says yes everywhere, and some of its callers would
then treat the open world as a mission. These get the answer "no" through the answer table ([coop.md](coop.md), "The
answer table for the game's online checks"), by the caller's return address:

| What | Callers |
|---|---|
| a defeated enemy gives experience, class points, and has its base experience | 0x6aa04, 0x6b5a8, 0xfec64 |
| the quest manager | 0xcff80 |
| a character model, a Skell model and a stand-in for scenes, for an entry of this game's own party, the leader's too | 0xc3b70, 0xc3fd8, 0xc5b20 |
| which party entry is Cross's, whoever leads | 0xc3da4 |
| fast travel, when the map (0x562cb8) or the map's state (0x4162dc) asks whether it is possible now | 0xf0c14 |
| the gauge of a field action that is held, such as a probe's | 0xe5358, 0xe5848, 0xe55f0, 0xe6768, 0xe6af4, 0xe56b0, 0xe639c, 0xe64f4 |

In a mission the host runs the gauges for everybody. Here each game still has a world of its own, so a joined game that
left them to the host would have a gauge that stays empty. The weather and the clock get no answer: the game's own
answer keeps a joined game's weather lottery off, as in a mission, and the room's creator sends its time and weather
([world.md](world.md)).

The game's session ends a little after the room does, and a story member can come back to its party entry in between.
The adapter therefore holds the table (`session_answers_hold`) from its start of the session to the session's end.
Without that the member would be built as a mission's character, whose weapon files are not loaded, and the game would
stop.

## Cost

Without a room the controller's update has one more call, which returns after one atomic load, and each hooked function
has one call that returns at once. No site is in a path that runs per draw or per object.

## What is tested

`tests/coop_game_test.py` builds `tests/coop_game_check.c`: the files above with stand-ins for the game's functions and
for the add-on, and up to three other members whose messages the test hands in. It covers the start's conditions as host
and as joiner, stations that come, leave and come back, the order of packets, sends and budgets per station, the session
messages with repeats and a late member, a start that is refused or never up, a session the game closes or does not let
go of, that a session sends nothing into a later room, the bound on each station's waiting packets, the hooks on another
thread, and that what was allocated is freed.

It does not show that the game accepts the session. That needs two copies of the game.
