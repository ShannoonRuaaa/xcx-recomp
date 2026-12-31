# The owner's enemies

In a co-op room the creator owns the world ([session.md](session.md), "the owner"), and that includes its enemies:
every game shows the owner's enemies, in the owner's places, moving as the owner's game moves them. This page is about
how they get to the other games, and how hits, deaths and rewards cross between them. Code:
`runtime/coop_enemies.c`, called from `runtime/coop_game.c`.

## What the game does in a mission

An online mission's enemies are network objects of type 4 that belong to the host.

- **The spawn.** A placement's spawn, main+0x384c60(&level, bank, ordinal, enemy, &place, scale, network, flag, yaw),
  takes the network path when its argument `network` is set and a session is up (main+0x45e710). On the host the
  interface makes the object (main+0x443de8, with the map, the placement, the enemy, the place, the turn, the scale,
  the level and the body's generation), the body factory builds the body with a network part (main+0xfd4b4), and the
  body holds the object at +0x1c8. With `network` set and the controller's byte +0x10e8 clear it makes no enemy at all
  (main+0x384d78).
- **The update.** The online controller updates each object of the host's (main+0x43af2c), which sends what changed.
  It does that itself only in a mission (the controller's byte +0x10e9), as for the players' objects
  ([players.md](players.md)).
- **The copies.** The other games read the objects. The step after a read (main+0x43b77c, from main+0x3b00d8) leaves an
  enemy's object as it is; a mission's other games build a copy of each with the game's builder main+0x124360 from a
  short description (id, generation, enemy, scale, level), which enters the copy in the list of remote enemies. That
  list has 64 places and takes the next one from a free stack whose count it does not check (main+0x37dfec).

In the open world every placement calls the spawn with `network` 0 (main+0x384aa0 takes it from the placement's row),
so each game makes its own enemies, and two games roll the same placement differently: one placement gave three of one
enemy on one game and five of another on the other.

## What co-op does

The owner's enemies are the shared ones; a game that joined shows copies of them and none of its own.

- **On the owner's game.** While the session is up, a placement's spawn (the call from main+0x384bac) gets `network`
  set, unless the controller's byte +0x10e8 is clear, so the game makes the enemy the way a mission's host does. The
  enemies that stood before the session were spawned locally: the owner gives each its object afterwards, the one
  nearest its player first, one per update, with the same call the network spawn makes (main+0x443de8) and the network
  part the network spawn's body gets. That call needs the placement each body came from and its enemy and scale, which
  only the spawn knows, so from the start of the game, while the co-op add-on is on, the local spawns of placements
  are noted: the body factory (main+0xfcc90, called from main+0x384ea8) is told the enemy and the scale, the
  placement's set-up of the body (main+0x384f70, called from main+0x384bcc) the body and its placement. Each update the
  owner runs the objects' own update (main+0x43af2c). Like a player's object, the object posts an event when its state
  differs from the last one it posted, which only a mission's controller takes; that word (+0x1788) is written first,
  so no event is posted.
- **On a game that joined.** While the session is up its placements spawn nothing: a placement's spawning update
  (main+0x383e40, which main+0x382aa8 calls once the placement's spawn timer has run out) does not run. That update
  takes the next waiting spawn off the placement's list (+0x178, count +0x1cc) before it spawns, so a spawn answered
  with no enemy would lose it, and the placement would not make that enemy again after the session (seen in the game:
  the joiner's own enemies stayed away after it left). Held at the entry, as the update's own early returns hold it,
  the timer stays run out and the waiting spawns stay on the list. The enemies its own placements made before it joined go, once, with the game's own retirement request
  (main+0x1ef7e0). For each of the owner's enemies whose object it has read (the step after a read, main+0x43b77c) it
  builds a copy with the game's builder (main+0x124360), once the object holds the owner's values (its keys at +0x58
  and its HP at +0x260/+0x264 have arrived, and the object is not removed), and only while the list of remote enemies
  has a free place. The copy's handle is the last node of that list. At most four are built in one update.
- **When the owner removes an enemy**, the session removes its object on every game, and the copy goes with it: the
  game's own removal. A copy that goes while this game's player stays is not built again; one that went with a change
  of scene (a travel, a reset) is built again.
  The joined game keeps the enemies it has read in 128 entries, and shows no new ones while all are taken ("more than
  128 of the owner's enemies at once" in its log). An entry whose copy went while this game's player stays is kept until
  the owner's object is gone too: at most one such entry is looked up an update, in turn, and is free then.
- **At the end.** On the owner's game each enemy keeps its body as a local one: its object is let go
  (main+0x43b0f0, main+0xbae8b0, while the session still holds it), its network part is removed (main+0x1ed5c4) and
  the body no longer holds it, as for a player ([players.md](players.md)). On a game that joined the copies are retired
  with the game's own request, and its placements' updates run again and spawn its own enemies.

### The action pool (10a)

What one game's actors do in a fight reaches the others as records of category 2: a hit (`0x20506`: target, source,
control word), attacks and Arts, battle counters (subtype 5) and a death (`0x2e`, then `0x2f` with its records, then
`0x33`). The game queues them per station (main+0x4568d0) and the controller's update (main+0x45fd50) hands the
batches to the pool's publisher (main+0x457900: main+0x456e50 per station, then the reliable ones by main+0x45d694)
only while the controller's byte +0x10e9 is set, as in a mission; otherwise main+0x4579b0 discards them
(main+0x457240). A hook at that function's entry (`rt_coop_record_publish`, runtime/coop_players.c) calls the
publisher instead while a session of the add-on runs. The byte stays clear, so nothing else of a mission runs, and
category 1 still never leaves (main+0x4568d0, [players.md](players.md)). The receiving game takes the records at
main+0x44139c, each case finding its actor (main+0x1f57d0) and dropping a record whose actor it does not have.

A record about another game's character (a hit on it, a heal, a reaction) goes to that character's game only: the game
finds the station (main+0x8208c, seven callers) by handing the character's party entry to a lookup by player number
(main+0x45eb50). In a mission the two are the same. In a room the first joined player has number 1 and stands in party
entry 3 on the owner's game, so the lookup answered none and the record was dropped: enemies hit that player and nothing
happened. `rt_coop_record_station` (runtime/coop_players.c) corrects the answer after that call to the station whose
character stands in the entry, and for a companion's copy to the owner's. The seven records name their actors by network
object, so they need no change on the receiving game. Played on two games, the joined player alone in a fight for a
minute: its HP stayed at 1543 of 1543 before, and went 1401, 1245, 943, 444, 274, 0 with the correction.

In the game (`r10a2`, the owner standing idle, the joiner attacking a shared enemy, a temporary readout of the owner's
enemy objects' HP at +0x264): the joiner's hit showed 99 on the enemy's tail, and the owner's enemy went from 61605
to 61507 HP. No other enemy of the owner's lost HP. The joiner's battle then ended within a few seconds: the owner's
game releases an enemy whose own side is not in the battle (main+0x4c3a8), which the engagement of 10c changes.

More runs on `scirpos-accepted`, each with temporary readouts (a copy's HP at +0x264 on the joiner, the calls asking
whether a defeated enemy gives experience and class points, and character record 0's experience +0x7c and class word
+0x2f6, as main+0x34a8c0 returns it):

| Run | Who fights | Joiner | Owner |
|---|---|---|---|
| `r10a4`, `r10a5` | both | the copy's HP follows the owner's enemy down to 0; the experience and class point calls once; its own Battle Spoils window | the same calls once; Battle Spoils |
| `r10a6` | the owner, the joiner stands by | sees the fight (damage numbers, Arts) and the copy dies; no reward call | the reward calls once |
| `r10a7` | both, then the joiner saves from its menu | experience 4753 to 4760, class word +1; the save written | the same values |
| `r10a8` | the joiner loads that save | experience 4760 and the class word as saved | its fresh copy of the save: 4753 |

Each game pays its own player from its own death handler and writes it to its own save: the copy's death record makes
the joiner's handler run, and a game that took no part in the fight gets nothing, the original's rule for a mission.
The items in the Battle Spoils window were taken but not checked in the save. A kill by the joiner alone is in the
next section.

### Who fights an enemy (10c)

An enemy's AI keeps a list of the actors it is in battle with (AI +0x158: rows at +0x10, their count at +0xb0, at most
20). Each row counts on its actor's battle counter (+0x2c0), and the game's combat manager calls a game in battle while
that counter is not 0. Where the AI takes up a fight it adds the actor that attacked (main+0x52050(list, actor, kind 2,
propagate 1), called at main+0x4cd0c), and the propagation (main+0x524dc) adds the attacker's party. While the online
session is up the propagation leaves this game's own player out, because in a mission every player's game adds its own.
Here only the owner's game has the enemy. When only a joiner fights it, the owner's list has no player of the owner's,
the owner is not in the battle, and in world mode 0 the game releases the enemy within seconds (main+0x4c3a8, run
`r10a2`).

On the owner, a hook at main+0x52050's entry (`rt_coop_enemy_engage`, runtime/coop_enemies.c) lets the call from
main+0x4cd0c run, then adds the owner's player to the same list with kind 2 and no propagation, as the propagation does
offline. The game's append skips a handle that is there and a full list. Every other caller of main+0x52050, and every
joined game, gets the game's own call. The earlier split-screen mod did the same on the owner (its V237, played). The
joiner needs nothing of its own: the owner's records give the joiner's player its row on the copy, and the copy's death
clears it.

In the game (`scirpos-accepted`, the owner standing, in `r10c2` 80 m away, the joiner attacking alone;
a temporary readout every second of this game's player's battle counter and of character record 0's experience +0x7c and
class word +0x2f6):

| Run | Joiner | Owner |
|---|---|---|
| `r10c1` | its enemy keeps fighting; after 2 minutes half its HP is gone; counter 1 | counter 1; the owner stood beside the fight and died of the enemy's attacks |
| `r10c2` | kills the enemy alone: counter 1, then 0; experience 4753 to 4759, class word +1; its Battle Spoils window, then the field out of battle | counter 1, then 0; experience +6, class word +1; its Battle Spoils window |

The step added the owner's row once per fight; the game called main+0x52050 from main+0x4cd0c 58 times in `r10c2`.

**Known limits.** The owner is in every fight a joiner takes up, wherever it stands (80 m away in `r10c2`): it shares
the kill, as offline a party member who stood by does, and the enemy can attack it, as in `r10c1`. Its missions count
such a kill too, so a kill mission can be done on the owner's game without the owner having fought for it. The battle counter is
left as the game keeps it; it returned to 0 on both games in every run, and the unit test checks that the owner's row
counts once however often the enemy takes the fight up, and that the counter is 0 once the dead enemy's list is cleared.
**The owner's Skell.** Offline the propagation gives each member two rows, its character (main+0x174eec) and its Skell
(main+0x1751f8). The step does the same for the owner: after the character's row it adds the Skell of party entry 0
(main+0x1df58d0, +0x10) with the same call, when there is one. The game's append skips a handle that is already there.
Without that row a joiner fighting from its Skell beside a riding owner had the enemy released on the owner's game. The
earlier split-screen mod did the same (its V238, played).

In the game (the Skell save on both games, both riding; the owner 80 m from a level 65 tyrant with 923673 HP; the
joiner warped 22 m from it, fighting alone with its Skell's Arts; a temporary readout every 2 s on the owner of its
character's and its Skell's battle counters and of its combat manager):

| Run | Owner |
|---|---|
| `s11dn4`, without the Skell's row | Skell counter 0 throughout, combat manager 0 throughout; the character's counter 1 now and then |
| `s11d5`, with it | character and Skell counters 1 and combat manager 1 for 68 s without a break, until the joiner killed the tyrant; the owner's Battle Spoils window lists its drops |

**A world that goes down.** A joiner's battle counter changes only by the owner's records: the joined game never adds
a row itself, and each of its counter changes comes from the record reader (the call at main+0x441550 of
main+0x1f0a30, unpublished); the owner's game makes them with main+0x1f0a30 published, from its append (main+0x521c8)
and its row release (main+0x527ac). The game adds the change without a test (main+0x1f0a54) and counts a battle while
the counter is not 0. A world that goes down on either game parts the two counts:

- **The owner's** (a game over, a fast travel, a map jump): its world reset takes the bodies down, and the copy of the
  joiner's player goes before the enemies' lists are cleared; the release skips a row whose handle no longer resolves
  (main+0x52770), so its counter change is never made or sent. The joiner then stayed in battle, with its battle view
  on a far enemy: after a game over in runs `r10d1`, `r10d4`, `r10d6` (counter 1 to the end, 129 to 204 s; `r10d9`
  traced it: the owner's companion took up a fight, the propagation added the joiner's copy with kind 4, and at the
  game over that list's four releases changed no counter of the copy), after the owner's warp of 600 m in `r10db`.
  The owner's enemies are all gone then, and with them every row of the joiner's player, so the owner counts each time
  its world goes down in its `WORLD` message ([world.md](world.md)), and on a change the joined game takes the count
  left away with the same call the records make (main+0x1f0a30(player, 0x20, -count, unpublished)), once its player
  stands in the world. The copies there of the owner's party (its player, its companions, their Skells, in party
  entries 1 to 3) kept their counts the same way: the owner's reset builds its own characters again at 0 and sends no
  release for the old ones (`r13c`: the owner's player and companion at 1 to the end after its warp). Their counts are
  taken away at the same time, logged as `the copies here of the owner's party left its battles`.
- **The joiner's** (its own travel): the game builds its player's character again with the counter at 0, while the
  owner's rows that counted on the old one stay until the owner's enemies let them go; their release then took the new
  one to -1, kept to the end (`r10dc`, `r10df`). The joined game keeps the count the old character had as rows that are
  not the new one's, and leaves out as many releases of the records (main+0x1f0a30's delta made 0 at its entry, for the
  call at main+0x441550 on this game's player only); a release that would take the counter below 0 is left out too,
  since on a joined game it can only be for a row whose +1 went to a character or a world that is gone. The owner's
  world going down forgets those rows as well.
- **The room's end** (the owner leaves, or the room closes, while the joiner fights): the owner's releases never come,
  and the retirement of the copies at the end takes no count away, since their lists do not hold the joiner's player.
  The joiner stayed in battle to the end of its run, with its battle view and without its minimap, its player's and
  its Skell's counters at 2 and its combat manager still counting it in (`bl3`). At the session's end the joined game
  takes the counts left of its player and its Skell (party entry 0) away with the same call
  (`coop_enemies.c`, `coop_enemies_end`), logged as `this game's player left the owner's battles: the session ended`.

Runs with the warp made once the player is in battle (a temporary plan line): `r10dg`, the owner warps 600 m: the
joiner logged `left the owner's battles: the owner's world went down (1)` and its counter stayed 0 to the end; `r10dh`,
the joiner warps: `built again in 1 of the owner's battles`, the owner's release then `counts 0`, the counter 0 to the
end; `r10dj`, the owner's game over: `the owner's world went down (1)` before the travel to the owner's restart, the counter
0 after it, and the next fight counted 1 and 0 again. `r13f`, the joiner alone in two fights, the owner 80 m away and in
them only through the added row, warps 600 m: the owner's load took 3.0 s (counter 2), and on the joiner `left the
owner's battles: the owner's world went down (2)` and `the copies here of the owner's party left its battles: the owner's
world went down (4)`, all counters 0 after it. `bl4`, the owner's game ends while the joiner fights (counters 3): `the session ended (6)`, all counters 0 and
the combat manager out of battle right after, the minimap back. No cheats in these runs.

### A copy defeated (10d)

The death handler (main+0x1a4204, event 0x2f) tells the game "this enemy was defeated" (main+0xef690(enemy data id, 0,
0), the call at main+0x1a4264). The quest manager's kill receiver (main+0xd5c74) and the squad and segment receivers
hear of a kill only from that call. The online mission's trackers among them (main+0x16faa8, through main+0x1715ec)
send their new count as a record of category 1 (type 0x26, main+0x456bd8), which a session does not queue
(`rt_coop_record_queue`), so a joiner's count stays on its own game and the owner cannot count it again (followed
through the four receivers of slot +0x128 in the review of #714). For a network copy (actor +0xd0 bit 6) the handler
skips the call (main+0x1a424c), because in a mission the copy's own game, the host's, makes it. A joiner's enemies are
all copies of the owner's, so its quests never counted a kill. The handler then gives this game its rewards only if it
was in the battle: the enemy's battle flags (+0xb6, bit 5) and the combat manager's participation (the object at
main+0x1d55678, +0x2e8).

On a joined game, right after the call that follows the skip (main+0x1a426c, which both ways reach), a copy that passes
those two tests is told defeated with the same call and arguments, once (`rt_coop_enemy_defeated`, runtime/
coop_enemies.c). A game that did not fight gets neither the rewards nor the count, as in a mission. The owner's own
enemies are not copies, and its handler makes the call itself. The earlier split-screen mod made the same call for a
copy (its V251) and counted and completed a kill mission on both games.

In the game (`scirpos-accepted`, the mission "Squashing Scirpos", five native scirpos, enemy 4032, counted in 8-bit
flag 386; `XCX_DEV_STATE_TRACE=1` logs the flag store's changes, and a temporary readout logged each call of the kill
receiver):

| Run | Joiner | Owner |
|---|---|---|
| `r10d2` | in three kills: the receiver called for each (4032, 4025, 4032); flag 386 0 to 1 to 2 | four kills; flag 386 0 to 1 to 2 |

The owner's fourth kill was its own: the joiner was not in the battle, and got no call, no count and no reward.

### While someone takes their spoils

Offline the enemies stand still from a battle's end until the Battle Spoils window is closed. The game counts pauses of
groups of characters, and two of them add up here: the battle manager's end pauses three groups (main+0xf30e0 with 0x38000
and 1, from step 1 to 2) and gives them back in its last step (main+0x698a8), which waits for the window; the window
pauses two of them, 0x30000, once more while it is open (main+0x41e638 at main+0x79c8b4, undone at main+0x79f26c). The
owner's game runs the enemies of all, so with its window open they stood still for every joiner and took no damage. The
main menu and the map pause nothing.

In a session the battle's end gives all three back right after it has asked for the window (`rt_coop_spoils_asked`,
after the call at main+0x6984c), and its last step then none (`rt_coop_battle_over`). Giving back 0x30000 alone changed
nothing: the third group, 0x8000, is the one that the enemies' behavior and their damage ask about (main+0xf3308 with
0x8000, for example at main+0x4bc6c and main+0x1a8640). The window's own pause is left out (`rt_coop_spoils_hold`, all
three in runtime/coop_enemies.c). This holds on every game, since a joiner may become the owner with its window open.
Only what was given back or left out is not undone later, so a session that begins or ends meanwhile leaves the counts
right. The battle's end decides anew each time: a return to the title ends a battle without its last step, and clears the
counts. A battle without spoils ends the same way, a step earlier than offline. The moments before the window, while the
experience and the notices show, still stop the enemies.

An enemy that a joiner kills meanwhile may owe the player at the window its spoils. The window shows the list of spoils
(main+0x1f7ac48, up to 20 groups, one an enemy) as it was when it opened, and its closing clears the list
(main+0x83ea0, called at main+0x79f238). `rt_coop_spoils_closing` keeps the groups that came later in memory of ours, and
`rt_coop_spoils_due` adds them to the list when the next battle's end is about to ask for the window (main+0x40a58c). They
do not stay in the list until then: the game refuses some things while it has spoils to show (main+0x5645ac), and a fast
travel clears it (main+0x121140). The session's end drops what is still kept.

### The rest of a fight

Hits, battle starts, deaths and rewards cross between the games as described above. How the rest of a fight works:

- **The owner's enemies on the owner** are its own bodies: the network spawn gives them an object, they are not copies.
  Its kill runs the game's death handler as offline, with experience and spoils through the answers of 4b
  ([provider.md](provider.md)); a tyrant it kills goes through the same handler (not shown). In the game (`fk1`) the
  owner fought one of its shared enemies beside the joiner, and the fight ran and ended as offline; its result window
  was not captured. 4b's runs showed a kill in a session paying 125 base experience and its spoils.
- **Quests.** The quest manager asks main+0xcff68 before it counts a kill and before its update looks at the running
  quests, and that asks the game's session test (main+0x45e710), which says yes while a room lasts, as in a mission,
  where quests are the mission's. Since 4b the answer table says no to that caller (return address main+0xcff80,
  [provider.md](provider.md)), so each game's quest manager works on its own save during a room as offline (run
  `r10d2`: the owner's count of an accepted kill mission rose at its kills). A joiner's quests hear of the kills of
  copies through 10d (above).
- **A joiner and the owner's enemies.** A joiner's hits reach the owner's enemy (10a), and with 10c the owner's game
  keeps the enemy in the fight and a joiner's kill rewards both (above); before 10c the owner's game released the enemy
  within seconds. Before 10a nothing reached it: in the game (`fk2`) the joiner fought a copy for 85 s, its TP rising,
  while the copy's HP bar stayed full and the owner's game showed no fight. With 10d a joiner's kill counts for its
  quests; whether a tyrant the joiner kills is marked defeated in its save is not shown.
- **Joining during a fight.** The main menu, where the Online screen is, does not open in a battle (+ opens the battle's
  item list, `fk1`), and `coop_start` joins when a save loads, so a game joins out of battle and retires no enemy it is
  fighting. An owner can be in a battle when a game joins: see "A fight that began before".

### A fight that began before (14b)

A game that joins while the others fight missed what was sent before it was there. Two things followed, both seen in runs
on one PC:

- **Counters below 0.** The joiner got the owner's releases of the running fight and none of its +1s, so the copies of
  the other characters in its party entries ended at -1. Its own player's count was guarded already.
- **No reward.** The battle start (event 0x14) is published once, when the enemy takes up the fight, and the record
  reader drops a record whose actor is not there. A copy built later never got the battle flag (+0xb6, bit 5), and the
  death handler rewards a game only with that flag ("A copy defeated"). A joiner that attacked a running fight damaged
  the enemy and got nothing for it.

The fix, both halves:

- **Releases.** On a joined game a record's release that would take the count of any character in this game's party
  entries (or its Skell) below 0 is left out, as it is for this game's player.
- **The list of fights.** The owner tells each joined game which of its shared enemies are fighting, by their objects'
  ids (`TYPE_FIGHTS`, at most 64), when the set changes and every second, also when it is empty. It is how things are
  now, like the lifts and the bosses, not the game's own record. Each joined game gives the battle start to its own copy
  with the game's event handler (main+0x1f07dc, on this game only), in this way:
  - A copy gets it once, and only while its battle flag is clear: the handler does not test the flag.
  - A copy gets it only once its motion part is ready (main+0x1f8068, the handler's own test), so an enemy whose copy is
    still being built waits.
  - A copy that was there and ready when its enemy first showed up in the list is left to the game's own record, which
    may still be on its way. The first list a game gets is the exception: its fights began before the game listened.
  - A copy that is built again (after a travel) needs it again.
  - An enemy that leaves the list (dead, or the fight ended) is forgotten. A start that came from the list and left the
    list again is logged, in case a list runs behind the game's own record of the end of a fight.

Rewards are as the game has them: the death handler still wants the flag and this game's participation, so a joiner that
only stands there gets nothing. At each death of a copy the log has both, the copy's +0xb6 and the combat manager's
+0x2e8.

**Known limits.** A copy that joined in the middle stays at 0 for rows it never saw. If the owner adds a row and then
releases an older one, the count can reach 0 while the copy still fights. A game that sits in the room for a long time is
covered too: a copy built after its travel gets the start from the list.

### The game's own checks

| Check | Why it is here |
|---|---|
| a placement's update is held only when its caller is main+0x382aac, on a game that joined, while the session is up | the owner's placements and every game outside a session spawn as before |
| the spawn's caller is main+0x384bac and its `network` is 0 | only a placement's own spawn changes; the call from main+0x385358 is left as it is |
| the controller's byte +0x10e8 is 1 before `network` is set | with it clear the game makes no enemy at all (main+0x384d78) |
| a body gets an object only while it stands, lives, has no object, no network part, is not remote and is not being removed | the network spawn makes the object for a body that has none |
| the object the call made is an enemy object, its generation is the body's, it is this game's, its enemy is the body's | the body holds only what the call made for it |
| a copy is built only while the list's free count is above 0 | the list takes the next place without a check (main+0x37dfec) |
| a copy is built only once its object holds the owner's values | the builder takes the enemy, scale and level from the object |

## Bosses

A quest's boss is an enemy of a placement's spawner like any other. A script asks for it by its pop id: RequestEnpop
(main+0x3df610) calls the spawner's request (main+0x3835a4), which needs the spawner's flag bit 0, builds its queue and
sets its state to 2. Or a quest enables the spawner by a condition: its condition method (main+0x383cd0) reads the
game's own quest state, and the budget pass (main+0x37eb98) serves a requested queue only for a spawner whose
condition passes. The spawner places the boss through its spawning update (main+0x383e40) and counts it in its list
(+0x214). The script follows it on its own spawner: CheckEnpop (main+0x3df690) reads flag bit 3, CheckExtinctEnpop
(main+0x3df7d0) bit 5, which the spawner's removal (main+0x382ba0) sets when the last enemy of a requested spawner
leaves, and CheckEnHpRatio (main+0x3df910) the HP of the one enemy in the list. Each game runs its own script on its
own save, so both games ask for the same boss.

In a room the owner's boss is the shared one, as for the other enemies, and the owner leads the story: a joined game's
boss comes when the owner's does.

- **A boss's spawner** is one a script asked for (flag bit 0), or a large enemy's (its size class `& 0xfe` is 4) whose
  row places no level of its own (the level range at +0x30/+0x34 of its row in the loaded bank is empty), which is how a
  quest's condition-enabled boss is laid out. Other spawners of a joined game stay held, as above.
- **A joined game** lets a boss's spawner run its spawning update only once the owner's copy of the enemy that update
  would place (the enemy of the next waiting spawn: the first in order, or the first whose timer has run out) stands
  within 150 m of the spawner, alive and not held by another spawner. The spawn is then answered with that copy, so
  the joined game's own spawner counts the shared boss and its own script follows it. The update takes its node off the
  queue before it spawns (main+0x384024..0x384044) and a spawn that answers 0 loses it, so the copy and the place it is
  held at are settled before the update runs, and the spawn (also one whose row asks for a network enemy itself, row
  +0x70) answers with that copy wherever the spawn's own place lies. Until then the update stays held (no waiting
  spawn is lost), also while no node is due, where the update would take none either (main+0x383fa4, main+0x383ff4).
  The game asks the owner for that spawner: its bank, row, enemy and place, up to 8 requests in one message
  (`TYPE_BOSSES`, 22 bytes each, with the game's story number when a script asked for the boss), sent when they change and every second. A spawner whose update has not come and
  waited for 120 updates (its bank unloaded, or it waits no more) gives its request up; with more than 8 waiting, the
  others stay held without a request until one is free.
- **At the enemy limit** the placement's update of a spawner (main+0x382a10) runs a spawner of size class 1 or 2 only
  while the manager's word main+0x26e1db0 is set (main+0x382a6c), which main+0x37cd00 sets while the live enemies
  (main+0x1f473c, type 5) are fewer than the manager's maximum (+0x10a4). On a joined game the owner's copies count
  there, so near many of them a boss's spawner never ran its update and never took the copy that stood there
  (TechnoOerba's runs at chapter 5's boss: 64 of 64 enemies, all copies). Taking the copy adds no enemy, so while the
  word is clear the update is run for a boss's spawner whose owner's copy has been chosen for it, when the original
  would have run it (not marked 0x8024, its list in use, its timer out); the original then goes on and, with the word
  clear, runs no update itself.
  The log's line for it ("ran at the enemy limit to take the owner's copy") comes from the update's spawn once the copy
  is taken, so an update run this way that placed nothing gives no line.
- **The owner** looks the spawner of that bank and row up in the placement manager's two containers with their own
  count and item methods, as the script's commands do. If its enemy is there or queued, or its own condition passes
  (its own script places it at its own time), nothing is done; if the spawner is being removed (state 4 or 5) it is
  asked again later. Otherwise it is asked with the script's own request, forced as ForceRequestEnpop does
  (main+0x3835a4(spawner, 0x64, 1)), and its condition method answers "passes" for it while the request stands (not
  extinct, and requested or with its enemy alive). The owner's boss is then a network enemy, and its copy comes to the
  joined game. A request is done with once the owner's spawner took it; every other answer can change (the spawner's
  bank loads, its enemy goes, its removal ends), so it is looked at again each time the requests come, which is every
  second. When a game leaves the room, what its station asked for is forgotten, and the condition answers for a spawner
  only while a game that asked for it is still there (or, for a boss the owner's story is past, until that boss is gone).
- **A boss the owner's story is past**: the owner's script asks for it no more while its spawner's condition still
  passes, so "at its own time" would be never, and the joined game's quest would wait for good (played: the owner at
  story 8, the joined game at the grexes of story 6, no enemies, no way out). When the owner's story number is higher
  than the joined game's, both have a script's boss there, and ten looks in a row (about ten seconds) found it so, the
  owner's spawner is asked as above. Once the boss is gone the spawner gets its "asked for", "appeared" and "extinct"
  bits back as they were, so its end is not taken for one of the owner's quest. The story number says nothing about a
  side mission, so when the owner's own script asks for that boss while it stands (`rt_coop_boss_requested` at the
  request's entry, main+0x3835a4), it is the owner's from then on and its end counts there too. The bits also stay as
  they are when the session ends while the boss lives. With the owner at the same step or behind,
  nothing is forced: its own script may still be about to ask, and RequestEnpop does nothing for a boss that is already
  extinct (main+0x3835ec).
- **A copy the owner removes during the session** (it walked or warped away) goes with the game's network removal,
  which leaves it in the joined game's spawner as the retirement below does, and the story step moved (TechnoOerba's
  runs at chapter 13's boss, 3 of 3). While the copy's body is still there and the owner's object is gone or its
  record marked removed, the copy leaves its spawner as at the end below, and no spawner takes it again while its body
  is still there; the spawner then waits for the owner's boss again. A copy that is built again (its body went with
  this game's world and the owner's object stands again) is the owner's standing boss once more, and a spawner takes
  it.
- **At the session's end** a joined game retires its copies with the game's own retirement (main+0x1ef7e0), which
  does not take a copy out of its spawner's list. A spawner that keeps counting one enemy whose handle no longer
  resolves answers CheckEnHpRatio with "at or below the ratio" (main+0x3dfa88), so a story script moves on as if the
  boss were beaten, and a spawner left counting it places nothing more (main+0x383efc..0x383f08). A living boss's copy
  therefore first leaves its spawner by the spawner's own removal (main+0x382ba0). A spawner a script asked for is
  then asked again at once with the script's request, which clears the "extinct" that removal sets: the script keeps
  waiting, and after the session the spawner places the game's own boss. A spawner no script asked for gets its enemy
  queued again by the removal itself (main+0x382e48..0x382ed8). The spawner was noted when it took the copy, and the
  game may have walked away from it since, so the two calls are made only while it is still that spawner: its bank's
  rows loaded, its bank and row as noted, the copy in its list (+0x1e8). A copy whose HP is 0 is left as the game has
  it: the boss's death is step 10.

| Check | Why it is here |
|---|---|
| a joined game's boss spawner runs only when an unheld copy of its next enemy stands within 150 m | the copy answers the spawn; a spawner that runs without one would place the game's own boss beside the owner's |
| a request names its bank, row and enemy, and a place that is finite and within 10,000 km | the owner looks its own spawner up by them; a record that cannot be one is not read |
| the owner asks its spawner only when its enemy is neither there, queued nor its own to place, or its story is past that boss | the owner's own script keeps its order; a second request would place a second boss |
| the condition answers "passes" only for a spawner the owner asked, while that request stands | the owner's other spawners keep their own conditions |
| a copy leaves its spawner before it is retired only while it lives | a beaten boss ends as the game has it |
| the removal and the request are called only for a spawner of a loaded bank, with the bank and row it had, that holds the copy | both write to the spawner, and its memory may be another object's once its bank unloaded |
| a request is kept only for a spawner that waited within the last 120 updates, and none is pushed out for another | a held spawner's update comes every frame while its timer is out (main+0x382a7c..0x382aa8); a request that changed every frame would be sent and looked up every frame |
| the spawn is answered only with a copy of the enemy the spawn names | the copy was chosen for the node read before the update; an update that took another node gets nothing rather than the wrong enemy |

## What is tested

`tests/coop_game_check.c`, `enemies()`, with the game's calls answered by a stand-in:

- the owner: no change without a session; the nearer of two enemies first, with the call's arguments (map, placement,
  enemy, scale, level, generation, place); a body the spawn did not note gets no object; each object updated once a step
  with its state posted first; a placement's spawn gets `network`, another caller's does not, and none while the byte is
  clear; a network spawn's enemy is updated; a removed object is not; at the end the enemies keep their bodies and lose
  their objects and parts;
- a placement's update runs without a session and on the owner's game;
- a joining game: its own enemy goes; its placement's update is held, another caller's is not, and its spawn is not
  changed; after the end the update runs again; objects of the
  owner's are built once each after their values arrived, its own objects and another caller's reads are not; a copy
  that went is built again only in a new world; none while the list is full; a removed object is not built; a copy
  that went while its object stands is neither built nor noted again, and the looks at the object leave its references
  as they were; twice as many enemies as there are entries come and go in one world, and each is shown; at the end the
  copies are retired.

In the game (two games on one computer, 640x360, the owner from a save in Noctilum, the joiner from a save in New Los
Angeles, 2026-12-18): the owner gave objects to its 56 enemies; the joiner travelled to it and built 56 copies, and
every 10 s the same 35 to 47 of them had moved the same 670 to 950 m on both games; no id twice. The owner warped 650 m
away: it spawned 33 enemies the network way, the joiner built 33 copies, and both then showed the same 20. A second
joiner, after the first left, built all 56 again. A joiner from the owner's own save at the owner's place retired its
27 own enemies and built the owner's 58; the pictures show the same enemies in the same places on both games, with no
second set.

The ends, with the game running on (each game left the room as the details screen's Leave does, by a temporary plan
line): the joiner left first and retired its 57 copies; its placements then spawned 57 enemies of its own at once, and
its picture shows the same three enemies beside it as before it joined. The owner left later: its 55 to 57 enemies kept
their bodies, alive, with no object and no network part, and went on moving (38 to 47 of them each time); later both
games spawned the same new enemies as evening came, and the owner's daytime ones went, on both. Then the owner's player
targeted the nearest of them and fought it: the enemy took damage and hit back (pictures). Before the hold of the
placement's update, the joiner's own enemies did not come back after it left: only ten spawned in 85 s, all of them
the evening's new ones. With the final code (no plan line), the owner's game quit, which ended the room for the
joiner: it retired its 57 copies, and its picture 50 s later shows its own three enemies beside it again.

Fights that began before (`fights_of_the_owner()`, `fights_on_a_joined_game()`): the owner sends an empty list, then the
fighting enemy's id, unchanged only once a second, a dead or ended one gone; a joined game starts the ready copy of the
first list, waits for one that is not ready, leaves one with the flag and a dead one, starts each once, starts a copy
built again, leaves a new fight's ready copy to the game's record, starts a copy built after its fight began, ignores an
older list and logs a start whose fight left the list; a release below 0 on another character or a Skell of this party
is left out.

Bosses (`bosses()`): the request's encoding and the rules; on a joined game a plain spawner and a boss's spawner held,
the requests sent for the two boss spawners waiting, the next enemy taken from the node whose time came, a spawner with
nothing queued held without a request, the update let run and the spawn answered with the owner's copy (also at a
place of the spawn's far from the spawner, and for a row that asks for a network enemy), nothing answered for another
enemy than the one read, a held copy not taken by a second spawner, a dead copy left in its spawner at the end, a
living one taken out of it before it is retired and its spawner asked again, not extinct, a condition boss's living
copy taken out with no request, and no call for a spawner whose row changed, whose bank is not loaded or that does not
hold the copy; ten spawners waiting with the message unchanged over five frames, and the requests of spawners that no
longer wait given up; on the owner the spawner asked once with the forced request, its condition answering until the
request ends, no request for a boss that is there, its own, not found or being removed, each looked at again only when
the requests come again (not found then loaded, there then gone, removal over), and in a room of three a station that
leaves: the condition answers no more, and the next game's first request at that station is taken.

Bosses in the game (the story fight at the Drowning Ring, both games from saves in front of its trigger, 2026-12-18):
with the owner first, the joined game's spawner of that boss (bank 5 row 602) waited, its request reached the owner
("there or on its way"), and once the owner's boss stood there the spawner took it; both pictures show the same boss.
With the joiner first, it walked into its scene and skipped it, its spawner waited and its request reached the owner
(its own script places it); the owner then triggered and the joiner's spawner took the owner's boss. The owner then
left the room in the fight: before the change of the end the joiner's script played the next scene and moved its story
step about 5 s later; with it, the spawner was asked again, no scene and no step followed, and its own boss stood there
at full HP and fought (picture).
With the joiner first and the owner warping 600 m away about 12 s into the fight (`bs8`, as TechnoOerba's chapter 13
runs), the joiner's copy left its spawner alive when the owner removed it, the spawner was asked again and waited for
the owner's boss, and the joiner's story stayed at 13004 to the end of the session (13005 before this). In that run
the spawner took the leaving copy once more in the same update before it went; a removed copy is now kept from that.

Not shown in the game: whether a copy plays its walking and other animations (its place follows the owner's; the
pictures did not show one up close), and more than 64 of the owner's enemies near a joining game. For bosses: the
boss's fight itself on both games and its death (step 10), a boss the owner's game removes while the session is up
(the joined game's spawner then counts a handle that no longer resolves, as before the end's handling), the changes of
2026-12-21 (requests looked at again, the copy chosen before the update, the end for a condition boss),
and the placement's set-up of the body (main+0x384f70) running for a copy the spawn was answered with (the mod skipped
it, where it changed the copy's place; no change was seen in these runs).
