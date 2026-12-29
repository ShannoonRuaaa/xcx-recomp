# Mod logic: game events, actions, rules and answers

A mod can react to what happens in the game without slowing it down. The game never waits for a mod: it fires an
event, and carries out the actions mods ask for at one safe point a frame. A mod reacts in one of two ways:

- **Rules** in its `mod.json` ([Rules](#rules)): no code, checked when the mod loads, run in C on the thread that fired
  the event, at about the cost of a function call. Counts, streaks, thresholds, one-time rewards and notices.
- **Lua** with `api=2` ([lua-mods.md](lua-mods.md), "Game events and actions (api=2)"): the script hears the same
  events on the mod thread, soon after they happen and in the order they happened (later while a save loads), and
  asks for the same actions. For what rules can't say (a loop over a list, state richer than numbers).

Either way a mod can also answer a question the game asks ([Answers](#answers)): how much better the chests of
defeated enemies should be right now, for example. The game reads an answer the mod gave ahead of time, or works out a
short sum of the mod's as it asks; it never waits for a script.

What a mod may rely on, and what it may not, is in [lua-mods.md](lua-mods.md), "What a mod may rely on".

Code: `runtime/mod_events.c` (events and the action queue), `runtime/mod_rules.c` (rules and answers), `runtime/chest_roll.c`
(the chest rank roll, which asks for an answer), `runtime/game_watch.c`
(fast travel, party wipe, zone moves and coming into New LA, noticed while a mod listens, and a defeat's family),
`runtime/game_field.c` (the defeat report and the field's HUD state), `runtime/mod_feats.c` (mods' feats),
`runtime/mod_game.c` (the Lua side). Tests:
`tests/mod_events_test.py`,
`tests/mod_rules_test.py`, `tests/chest_roll_test.py`, `tests/game_watch_test.py`, `tests/game_field_test.py`,
`tests/feats_test.py`, `tests/mods/test_game.py`.

## Events

| Event | Fields |
|---|---|
| `enemy.defeated` | `row` (the enemy's row), `family`, `kind` (the family, or a number of its own for an enemy without one), `own` (0 when the game doesn't count it for this player) |
| `chest.dropped` | `row` (the enemy that left it), `rank` (1 gold, 2 silver, 3 bronze) |
| `save.loaded` | |
| `zone.entered` | `zone`, `from` (0 for the first zone after a load) |
| `zone.moved` | `zone`, `from` (a move to another area by any route) |
| `city.entered` | `zone`, `from` |
| `fast.traveled` | |
| `party.wiped` | |

- `enemy.defeated` comes from the game's own defeat report, the one its squad tasks hear, so every defeat counts the
  same way whoever landed the blow. `family` is the enemy's family as the game counts it for its statistics (0 for an
  enemy it counts under none); `kind` is `family` when there is one, so a mod can tell a run of the same kind of enemy.
  `own` is 1 for a defeat of this player's party. It is 0 only in a co-op session, when the game doesn't count the defeat in
  this player's statistics: another player made it, or nobody did (a fall). The `family` of such a defeat is 0. A streak that
  a partner shouldn't break asks `event.own == 1`.
- `chest.dropped` fires for each chest a defeated enemy leaves, as the game rolls its rank: after that enemy's
  `enemy.defeated`, before the chest is opened. An enemy can leave several, or none.
  In co-op it can come for another player's defeat too, after an `enemy.defeated` whose `own` is 0.
- `chest.dropped` and `own` came after the rest: a mod that uses either names the capability `chest-events` in
  `"requires"`, so an older build leaves the mod out and says why. A script can also ask `host.has('game.chest.dropped')`
  and `host.has('enemy.defeated.own')`.
- `save.loaded` fires once the world is up with that save (a New Game counts as a load; switching mods in the Mods tab
  does not). Whatever a mod keeps for one save is reset here. A mod turned on while a save is up hears its first one at
  the next load.
- `zone.entered` fires when the party is in another zone than the last one it saw, on foot or not; `zone.moved` only
  for a move the game makes itself (a door, a story or mission warp, a map jump, fast travel), with the zone it
  started in, so walking across a border is not a move.
- `city.entered` fires when the party comes into New LA from the field, on foot, by Skell or flying; moving between
  its districts or out of it is no entry.

The game watch notices `fast.traveled`, `party.wiped`, `zone.moved` and `city.entered` only while a mod listens for one of them. The events need the game's 2.0.0 update,
where the hooks they come from were checked; on another build none fire. That build registers the capability
`game-events` (`docs/mod-state.md`, "Mods that need a capability"): a mod whose data needs its script names it, so on
another build it is not applied at all rather than half. A mod whose data needs its rules names `mod-rules` the same
way: it is on where the events are, and a build from before the rules doesn't know it.

## Actions

The counts below are this build's; a script reads them in `host.limits`.

Every action is checked and queued (today 32 at most; a full queue refuses), then carried out at the start of a game
frame, today at most 8 a frame and at most 8 items added a frame (a give of more goes on over the next frames, and what is queued
after it waits), only while a save is up and settled: for about 2 seconds after a load or a fast travel they wait.
Actions asked for before a save load are dropped. Every action is refused on a game build without the frame hook
(anything but 2.0.0) and with `XCX_MOD_STATE=0`, since nothing would carry it out. A mod that was turned
off in the Mods tab stops at once; one that waits for the next start to stop hears no event and is refused until then.

| Action | Does |
|---|---|
| flag *name* *value* | sets a flag the mod's `mod.json` declares (`docs/mod-state.md`) |
| give *type* *id* *count* | adds an item through the game's own add, as a reward would (type 1-63 but 27, id 1-8191, count 1-99) |
| toast *text* | a notice card at the top left of the field, for 4 seconds, when the field is quiet |
| tutorial | opens the mod's tutorial in the game's tip window, once in a save, when the field is free ([Tutorials](https://github.com/jmars125/xcx-recomp/blob/master/docs/tutorials.md#from-any-mod)); it isn't queued, and waits for the field itself |

A toast waits while the game's map, a menu, a cutscene or a movie is up, and while the game shows a notice of its own
in that corner or a feat's card is up; one that is up hides then too. Toasts show one at a time; at most 4 wait, and a
fifth pushes out the oldest (the log says so).

## Rules

A mod's `mod.json` may carry a `"logic"` object beside its data:

```json
"logic": {
  "values": {"tyrant-kills": {"keep": "save"}, "paid": {"keep": "save"}, "streak": {"max": 99}, "last-kind": {}},
  "texts":  {"badge": {"en": "Hunter badge: {n} tyrants", "fr": "Insigne de chasseur : {n} tyrans"}},
  "rules": [
    {"on": "enemy.defeated", "if": ["event.family == 600"], "do": ["add tyrant-kills 1"]},
    {"on": "enemy.defeated", "if": ["tyrant-kills >= 10", "paid == 0"],
     "do": ["set paid 1", "flag hunter-badge 1", "give 3 1201 1", "toast badge tyrant-kills"]},
    {"on": "enemy.defeated", "if": ["streak > 0", "last-kind == event.kind"], "do": ["add streak 1"],
     "else": ["set last-kind event.kind", "set streak 1"]},
    {"on": ["party.wiped", "fast.traveled", "zone.moved", "city.entered"], "do": ["set streak 0"]}
  ]
}
```

A rule runs *on* one or more events: when every *if* holds it runs *do*, otherwise *else*. Every rule of an event runs,
in order. A rule has no loop and runs no other rule, so an event costs at most its rules' conditions and actions.

- **Values** are whole numbers from 0 up to `max` (default 4294967295); `add` stops at `max`, `sub` at 0. A value
  starts at 0 with each save load (`"keep": "load"`, the default), or, with `"keep": "save"`, is kept with the save (in
  the mod state, as `logic/<name>`). `set`, `add` and `sub` apply at once, so the rules below see the new value in the
  same event. A value's or text's name starts with a lower case letter, then lower case letters, digits, `-`, `_` and
  `.`, 47 bytes at most, and doesn't start with `event.`.
- **Conditions**: `A == B` (also `!=`, `<`, `<=`, `>`, `>=`), a single operand (true when not 0), `not ...` and
  `chance N` (N in 100, rolled from a per-save seed and the number of events this mod's rules have run on, never the
  clock, so the same events roll the same way; the seed is kept in the mod state as `logic/_seed`, made at the first
  load of a save by a mod that rolls). `chance` is the only randomness rules have, and the rules read nothing else that
  differs between two games (no clock), so when co-op shares rules, the game that decides an event makes the roll
  and the other takes its outcome. Operands are numbers (decimal, or `0x` hex in lower case), the mod's values,
  `event.<field>` (the fields in the table above; a rule on several events may read only a field they all have) and
  `flag:<name>` (a flag its `mod.json` declares in `"flags"`, checked when the rules load; in a rule a flag's name is
  lower case letters, digits, `.`, `_`, `:`, `/` and `-`).
- **Actions**: `set`, `add`, `sub`, `tutorial`, a word alone (`"requires": ["mod-tutorials"]`), and the queued ones above: `flag <name> <operand>`, `give <type> <id> <count>`,
  `toast <text> [operand]`, and `feat-add <feat> <operand>` / `feat-raise <feat> <operand>` ([Feats](#feats)), counted at
  once. A queued action takes its operands as they are when the rule runs; a number written in a `give` is checked when
  the rules load. Once one of a mod's queued actions is refused, for any reason (a full queue,
  a value too big for the flag, a count out of range), the rest of its queued actions in that event are skipped. A
  toast names an entry of `"texts"`; `{n}` in it is the operand. The text is picked by the game's language: the exact
  code, then the language without its region, then `en`, then the first given. Each text has at least one language; each is UTF-8 without control characters, of 1 to 95 bytes
  with each `{n}` counted as 10 (the longest number), so a toast is never cut.
- **Shared or local**: `set`, `add`, `sub`, `flag`, `give` and answers change what two games in co-op must agree on
  (shared); `toast`, `tutorial`, `feat-add` and `feat-raise` stay in the game that does them (local). A mod whose rules only do local
  actions may say `"coop": "local"`
  ([lua-mods.md](lua-mods.md)); one with any shared action should be `"shared"`, the default (nothing checks it yet).
- A Lua package with the same id reads the values with `host.value(name)` ([lua-mods.md](lua-mods.md)).
- **Later additions** to rules (an event, a condition, an action) each come with a capability name of their own,
  registered as `mod-rules` is (`docs/mod-state.md`, "Mods that need a capability"). A mod that uses one
  lists it in `"requires"`, so an older build leaves the mod out whole instead of failing its rules. Without it, an
  older build fails the rules and says which event or action it lacks.

Limits (this build's): 64 rules, 8 conditions and 8 actions a rule, 32 values, 8 tables of 32 rows, 16 texts of up to 95 bytes in up to 10 languages, 16
flags of up to 95 bytes, 8 feats, 128 answers of scripts, sums of 24 parts with 8 brackets inside each other; 264 mods with rules, so every
game-file mod that can be on (256 at once) may carry some. On a game build without the event hooks
the rules load but no event fires.

The rules are the mod's by its `mod.json` `"id"`, as the mod state counts it: their kept values and flags are that
mod's, and a Lua package with that id reads them. A mod whose id the mod state refuses, or one a mod above it in the
list already has, gets no rules (and a line under its row).

A mistake leaves all of that mod's rules out, and the log says where, for example
`rule 1, if 1 "chain >> 0": ...` followed by what is wrong. The F1 Mods tab says so under the mod's row ("Its rules are
off: rule 1 in its mod.json has an error"), a status line (`docs/mod-status.md`) that stays until the mod is fixed or
turned off; the line points to the log for the details. The rules are read again whenever the enabled mods change
(each enabled mod's `mod.json` read whole, on the present thread, at that change only); a mod whose `"logic"` is
unchanged keeps its values and its rolls, so switching another mod resets nothing. A mod turned on while a save is up
starts counting once the mod state has its values for that save, from the save's kept values. [`xcx.exe --check-mod`](mods/06-test-your-mod.md#check-the-files)
gives the line and column too, without starting the game.

The rules listen only to the events a loaded mod's rules name (and `save.loaded`), so with no rules the game watch
stays idle; an event a mod's rules once named stays listened to until the next start, even after that mod is turned
off. A flag a rule names is read from the mod state at most once an event, and a kept value is written there once an
event, only when it changed.

## Feats

A mod can put records of its own on the Feats screen (the game menu's Intel > Feats): a section under the mod's
heading, each record with a name, what it counts and four tier goals. The mod declares them and reports counts. The
rest is the same as for the game's feats: the tiers and their dates, the card when one is earned, the NEW mark, and the
Feats mod, which turns the screen off while counting goes on.

Rules declare them in `"logic"`; a script uses `host.feats` ([lua-mods.md](lua-mods.md), "Feats").

```json
"logic": {
  "values": {"run": {}},
  "feats": {
    "title": {"en": "Hunter", "fr": "Chasseur"},
    "records": [
      {"id": "kills", "name": "Enemies defeated", "desc": "Every enemy the party brought down.",
       "goals": [50, 250, 1000, 5000]},
      {"id": "best-run", "name": "Unbroken", "desc": "Most enemies defeated in a row without the party falling.",
       "goals": [10, 50, 150, 500]}
    ]
  },
  "rules": [
    {"on": "enemy.defeated", "do": ["feat-add kills 1", "add run 1", "feat-raise best-run run"]},
    {"on": ["party.wiped", "save.loaded"], "do": ["set run 0"]}
  ]
}
```

- `feat-add` adds to a record; `feat-raise` keeps the higher of the record and the number, for a best. A record never
  goes down, and a tier once earned stays earned.
- **Texts** are a string (English) or an object of languages with `en` among them. The screen picks its own
  language, then that language without the region, then `en`. `name` and `title` are up to 63 bytes, `desc` up to 191,
  in 10 languages at most.
- **`"compact": true`** beside `title` gives the section one-line cards (name, record and tier) with "2 / 6" in its
  heading: how many of its records have been started. For several records of one kind. What a card leaves out is in the
  window at the right, as for every card.
- **Goals** are four whole numbers, each higher than the last, from 1.
- **Ids are the mod's own** (lower case letters, digits, `-`, `_`, `.`, a letter first, 24 at most), and no other
  mod's can clash with them. A record is kept with each save as `<mod id>/<feat id>`, so **never change a released
  id**: a new one starts from nothing.
- **A mod that is removed or turned off** takes its section off the screen. Its records stay with each save that had
  them and are back when the mod is. A feat a new version no longer declares is treated the same way. Nothing is
  written to the game's own save.
- **A count belongs to the save it was made under**: one still waiting when another save loads is dropped. Records
  count only while a save is loaded, from when the mod first runs with it; to carry over a number the mod already keeps
  (a `"keep": "save"` value), `feat-raise` it on `save.loaded`.
- Limits: 8 feats a mod; 16 mods and 64 feats between them.

## Answers

Some things the game decides at one moment, with no time to run a mod's script: it asks for a number and goes on. A mod gives
its number ahead of time, or as a short [sum](#sums) over what the game knows only as it asks, and the answers of all mods are added up.

| Question | The number | Limit | What a sum can read |
|---|---|---|---|
| `chest-bonus` | percentage points added to the chance of each rank a defeated enemy's chest can have | 30, all mods together | `ask.box`: the row of the enemy's chest table (`DRP_BoxTable`); `ask.bonus`: the points this enemy's own buffs and debuffs add to the roll (the Drop Sensor debuff, 2 to 12), 0 for most |

`chest-bonus` is asked each time the game rolls the rank of a chest a defeated enemy leaves (an enemy can leave several).
The game rolls as it always does, with the points on top of the bonus the roll already has: a rank the enemy can't drop
stays at 0, and no chance goes past 100. A chest that is already on the ground keeps its rank.

A mod answers in its rules, with one of its values (or a sum) as it is or through a table:

```json
"logic": {
  "values":  {"kind": {}, "chain": {"max": 999}},
  "tables":  {"levels": [[0, 0], [5, 5], [10, 10], [20, 15], [35, 20]]},
  "answers": {"chest-bonus": {"from": "chain", "through": "levels"}},
  "rules": [
    {"on": "enemy.defeated", "if": ["chain > 0", "kind == event.kind"], "do": ["add chain 1"],
     "else": ["set kind event.kind", "set chain 1"]},
    {"on": ["party.wiped", "fast.traveled", "zone.moved", "city.entered"], "do": ["set chain 0"]}
  ]
}
```

- **Tables** turn a value into another number. Each row is `[from, answer]`: the first starts at 0, each `from` is higher
  than the one before, and a value gets the answer of the last row it reaches. Here a chain of 5 to 9 gives 5, and 35 or
  more gives 20. A table's name follows the rules of a value's.
- **The answer follows the value.** The rules of a defeat run before the game rolls that enemy's chests, so the defeat
  that makes a chain 5 already has the better chests.
- **`"requires": ["mod-rules", "answer-chest-bonus"]`** in the `mod.json` keeps the mod whole: each question comes with a
  capability of its own, on where the game asks it (the 2.0.0 update). A build without it leaves the mod out. Without the
  line, a build that knows rules but no answers leaves all of the mod's rules out and logs the part it doesn't know; a
  build older than rules (0.2) ignores them without a word.
- **A Lua mod** answers with `host.answer.set(question, number)` ([lua-mods.md](lua-mods.md)). It runs a moment after the
  event, so that enemy's chests may be rolled with its answer from before. Where the exact defeat matters, use rules.
- **A mod that is off answers nothing.** Its number is out of the sum as soon as it is switched off in the Mods tab, its
  rules break, or its script stops with an error. A Lua mod that isn't in the list of game-file mods
  (`romfs-enabled.txt`) is the exception: it runs, and answers, until the next start. With no mod answering, the game rolls exactly as it does without mods.
- **After a load** the rules answer with the new save's values, as soon as those are in place, never with the last save's.
  A script's answer stands until the script changes it.
- **In co-op** a mod's answer changes only the rolls of the game it runs in.

### Sums

`"from"` takes a short sum in place of a value's name:

```json
"requires": ["mod-rules", "ask-chest-bonus"],
"logic": {
  "values":  {"kind": {}, "chain": {"max": 999}},
  "answers": {"chest-bonus": {"from": "min(chain, max(30 - ask.bonus, 0))"}},
  "rules": [
    {"on": "enemy.defeated", "if": ["chain > 0", "kind == event.kind"], "do": ["add chain 1"],
     "else": ["set kind event.kind", "set chain 1"]}
  ]
}
```

Here each defeat of the same kind in a row adds a point, up to 30 points together with the enemy's own bonus. What the party's
skills add is not in `ask.bonus`: the game adds it later, inside the roll.

- **It reads** numbers, the mod's values, and `ask.<input>`: what the game knows only as it asks (the table above). To use a flag or
  an event's field, set a value from it in a rule.
- **It has** `+ - * /`, `== != < <= > >=` (1 when true, 0 when not), `min(a, b)`, `max(a, b)` and brackets. `(ask.box == 7) * 10`
  is 10 for one chest table and 0 for every other. A name can hold a `-`, so put a space on both sides of a `-` that takes away.
  A value of the mod named `min`, `max` or `ask.box` is read as that value.
- **Whole numbers**: `/` drops the rest, and dividing by 0 gives 0. A sum may go below 0 on the way (write `0 - 5`, not `-5`); below 0 at the end counts as 0.
  Past the end of 64 bits on the way it stays at that end, and the result is at most 4294967295.
- **At most 24** numbers, names and signs, and 8 brackets inside each other.
- **It changes nothing and keeps nothing.** Once the mod is off, the next roll is made without it.
- **`ask-chest-bonus`** in `"requires"` is the capability for all of this, a sum without an `ask.` too; it covers
  `answer-chest-bonus`. A build without it leaves the mod out. With `answer-chest-bonus` alone, a build that knows answers but
  no sums loads the mod without its rules and logs the sum as no value of the mod.

A script's answer stays one number given ahead (`host.answer.set`).

`examples/mods/kill-chain-rules/mod.json` is the chain through a table above, with notices: Kill Chain in its simplest form, with no counter on
the screen. Copy its folder into `mods/` and turn on `kill-chain-rules` in the Mods tab, with Kill Chain itself off: together
their points add up. A mod of rules alone needs no `romfs` folder.
`examples/mods/gold-chests/mod.json` counts the player's own defeats since the last gold chest and says so when the next one drops.

## What it costs

Measured with the real code (`tests/mod_rules_check.c bench`, the Lua host's driver with `MOD_TEST_GAME=bench:N`, a
fight with `XCX_MOD_EVENTS_TEST=log`, and the watch's update timed on its own) on a desktop and a Steam Deck LCD.

Per presented frame, on the present thread (desktop):

| | Cost |
|---|---|
| no mod listening | about 0.1 us (a few atomic loads and four uncontended locks; nothing is read from the game) |
| a mod listening for a watched event | about 1.2 us (the zone: three reads of game memory, 0.4 us each) |
| a `zone.entered` listener too | about 1.2 us more (the zone, read again) |
| tracking a map jump (up to 15 s after one) | a few reads more for the party's position |

Per `enemy.defeated`, on the thread that fired it:

| | Desktop | Steam Deck |
|---|---|---|
| no mod listening | 3 ns | 10 ns |
| a chain of defeats as rules (the 2 rules above, without the answer) | 20 ns | 60 ns |
| one mod of 64 rules, each with 8 conditions and 8 actions | 2.1 us | 5.7 us |
| 16 such mods | 34 us | 85-92 us |
| 32 such mods | 84-90 us | 190-206 us |

| an action queued | 65 ns | 125 ns |
| 8 actions queued and one frame's drain | 0.6 us | 1.2 us |

On top of that, in one event each mod's rules read at most its 16 flags and write at most its 32 kept values through
the mod state: a short lock in `runtime/mod_state.c` each, and a look-up of the value by its hash.

The costliest frame is a give: each item added is a call of the game's own add, so a frame that adds its 8 took
0.13-0.23 ms on a desktop in the game (0.5 ms for the first give after a start).

A question costs the game one read of a number (about 1 ns), a few times per defeated enemy. While a mod's rules answer, each
event also adds the answers up, and each frame checks whether a save was loaded. Once an answer reads an
`ask.`, every mod's answer to that question is worked out as the game asks, on the game's thread: about 45 ns on a desktop for one
mod with a sum of 9 parts (`bench`, outside the game), and in the game two short locks of the mod state more.

A Lua handler runs on the mod thread, never the game's: a typical one (a count, a table lookup, an action) takes
3.2 us per event on the Deck, with the mod's memory at 33 KiB of its 1 MiB. In the game a desktop's handler ran
33-100 us after the defeat fired (mean 60 us), the queue and the wake included. These are measurements of one build,
not promises: a handler may hear an event later (during a load, or with many mods), and a mod is written for that.

### How many Lua mods

64 script mods run at once ([lua-mods.md](lua-mods.md)); the first 64 in `enabled.txt` start and the Mods tab and XCX
Setup refuse a 65th. Measured on the Steam Deck LCD (mod thread alone, the game not running; 3 runs each):

| Mods hearing a defeat | Start-up, light mods | Start-up, 160 KiB mods | Lua memory | Per event, light handlers | Per event, every mod near its floor |
|---|---|---|---|---|---|
| 16 | 1.5 ms | 8.6 ms | 0.5 MiB | 17 µs | 85 µs |
| 64 | 5.7 ms | 25 ms | 2.0 MiB (10 MiB at 160 KiB) | 89 µs | 300-370 µs |
| 128 (measured, not shipped) | 7.6-10.8 ms | 47 ms | 3.9 MiB (18 MiB) | 185-240 µs | 570 µs |

A light handler costs 1-2 µs, about 90 µs a mod at start. The game thread pays only the event's copy; the rest is the
mod thread's. Each game event gives its mods a pool of 24,000 Lua steps plus 1,000 per listener, and the mods before a
listener can't take its 1,000: a mod within that floor never misses an event, however many mods there are. The most
one event can cost grows with the listeners: at 64, 88,000 steps, about 0.35 ms on the Deck (64 heavy mods measured
250 µs). Lua memory has a cap for all mods together (32 MiB) besides each mod's 1 MiB.

Why 64 and not 128: 128 measured fine on the mod thread, but each Lua mod also has a row of about 15 KiB in the Mods
tab's views (a megabyte at 64), the worst event doubles, and the other limits a Lua mod meets (mod.json pages, status lines, the data merges) are 64 too.
A mod.json that names a script is a game-file mod as well, and 256 game-file mods are on at once: past them its data
half is left out, and its script then hears no game event (the log says why). Raising `MOD_LIMIT`
(runtime/mod_settings.h) also needs XCX Setup's `LUA_ON_MAX` (installer/mods.py), the Mods tab's text and
`MOD_GAME_OWNERS` (runtime/mod_game.h) to follow.

## Test keys

- `XCX_MOD_EVENTS_TEST` (`docs/testing.md`): `log` logs every event, how long each took to reach the Lua
  handlers that heard it, and every chest roll with the mods' part in it; `toast` also queues a toast on each defeat; `item:<type>:<id>` also gives one of that item at
  the first defeat.
