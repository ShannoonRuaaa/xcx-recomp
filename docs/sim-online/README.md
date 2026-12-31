# Simulated online

Xenoblade X was built around being online. Squads, hourly squad tasks, the Player List, followed players and
friends, Global Nemesis, scouting other players' avatars, leaderboards, and the eight divisions that tied it
together all assumed a server. The recomp can't reach that server, so without help all of it sits empty: Connect to
Server fails, and a large part of the game's design goes unused.

Simulated online fills that gap. The game believes it is online: simulated online answers the questions its server used
to answer, on this computer. Nothing connects to the internet, and the game's screens stay the game's.

It works with game version 2.0.0 and is off by default. One setting turns it on: Online mode, Simulated. Its cost and
limits are in [design.md](design.md#cost-and-limits).

Connect to Server works and Quick Assignment puts you in a squad of BLADEs generated on this computer: a pool of
players with names, looks, levels, classes, gear and habits of their own, who come and go with the real clock and grow
over real weeks, shown in the game's own Player List, with an hourly squad task they work on with you. One Online
mode row decides who serves each Online option, so co-op can take over any of them. More parts follow,
each with its own pages.

![The game's squad screen with the squad choices.](../images/sim-online-squad.webp)
*The squad screen*

## Pages

| Page | For | What it covers |
|---|---|---|
| [settings.md](settings.md) | players | every online setting, its `xcx.ini` key and what it changes |
| [squad-and-pool.md](squad-and-pool.md) | players, reviewers | connecting, the BLADE pool, the squad over the day, levels and pace |
| [builds-and-looks.md](builds-and-looks.md) | players, reviewers | how each BLADE's class, gear, arts, skills, soul voices and look are chosen |
| [squad-tasks.md](squad-tasks.md) | players, reviewers | hourly squad tasks without a server |
| [coop.md](coop.md) | co-op authors, reviewers | the four modes, the routing table, the session, the answer table for the online checks, held party entries, the overlap check |
| [wire.md](wire.md) | co-op authors, reviewers | the co-op datagram: its 16-byte header, splitting a message over datagrams and joining it |
| [hub.md](hub.md) | co-op authors, reviewers | the co-op hub: a room's seats, what it forwards and drops, its control messages |
| [transport.md](transport.md) | co-op authors, reviewers | the co-op transport: joining a room, messages, the packet budget, its threads, the `loopback` and `dtls` backends |
| [invite.md](invite.md) | co-op authors, reviewers | the invite to a room on another computer: what it holds, who can read it |
| [link.md](link.md) | co-op authors, reviewers | the encrypted link between two members: what it protects, its states, its limits |
| [session.md](session.md) | co-op authors, reviewers | the co-op session and roster: members, peer ids and game stations, the owner, generations, what is told and in what order |
| [addon.md](addon.md) | co-op authors, reviewers | the built-in co-op add-on: its settings, a room from the Create and Join cards or from the settings, what the screens and the log are told |
| [provider.md](provider.md) | co-op authors, reviewers | the game's own play session in a co-op room: its network backend, start and end, session messages, hook sites |
| [players.md](players.md) | co-op authors, reviewers | the members' characters in each other's world: party entries, the story members meanwhile, what stays out of the save |
| [world.md](world.md) | co-op authors, reviewers | the room's creator's clock and weather on the other games, travelling with the creator, and lifts |
| [enemies.md](enemies.md) | co-op authors, reviewers | the room's creator's enemies on the other games: the spawn, the objects, the copies |
| [design.md](design.md) | everyone | how simulated online hooks the game, who owns each Online option, what is code |
| [hooks.md](hooks.md) | reviewers, contributors | every patch site, what it replaces and why |
| [saves.md](saves.md) | everyone | what is written where, and why a save stays safe |

## What it is not

- **Not a server.** There is no networking, no shared world between computers, no accounts.
- **Not co-op.** Its BLADEs are simulated. To play with real people, see [playing co-op with friends](../coop-with-friends.md)
  and [split screen](../split-screen.md); [coop.md](coop.md) says how the two work side by side.
