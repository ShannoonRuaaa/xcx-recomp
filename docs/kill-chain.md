# Kill Chain

Hunt one family of enemies and the rewards get better the longer you keep at it. With **Kill Chain** on, defeating enemies
of one family one after another builds a chain, and from 5 in a row a better battle-spoils chest gets more likely.

**Kill Chain** is one of our mods, off by default: turn it on in the mod catalog (F1, **Mods**). With it on, a chain raises
the odds of a better chest, with a counter under the minimap:

| In a row | Added to the chance of each chest rank |
|---|---|
| 5 | 5 percentage points |
| 10 | 10 |
| 20 | 15 |
| 35 | 20 |

The defeat that reaches a level already counts for the chest of that enemy.

A rank an enemy can't drop stays at no chance, so a chain never gives a chest the game wouldn't.

The switch applies in play, and starts a new chain. With the mod off, chests are as in the game. It needs game version 2.0.0: on
another version it is left out.

The first time you turn it on, the game makes the mod ready with the tools of XCX Setup, which takes a moment. So Setup has to stay
on this PC. When the game can't find it, or finds one that is too old, the mod stays off and its row says what to do
([wasm-mods.md](wasm-mods.md), "On the player's PC").

## The counter

From 5 in a row the length of the chain shows under the minimap (under the fuel gauge in a Skell), in the color of its
level, with a bar that fills toward the next one. A line under it says so when a level is reached. It lights up while your
target is of the chain's family, so you can tell before you attack. When a chain ends, the counter breaks apart. It hides
with the game's own HUD, over the map, the menus, cutscenes and movies.

![The chain counter under the minimap, reading 36 in the orange of the top level.](images/kill-chain-counter.webp)
*A chain of 36, at the top level*

## What ends a chain

- Defeating an enemy of another family, tyrants included.
- Fast travel, and a door or a story scene that takes the party to another area.
- Coming into New LA, on foot, in a Skell or flying.
- The whole party falling.
- Loading a save or going back to the title. These end it without the break.

Crossing from one continent into the next, leaving New LA and moving between its districts keep the chain. So does a door
or a scene that puts the party down in the same area; fast travel ends it wherever it lands.

## In co-op

Each player has a chain of their own, and each game rolls its own chests with its own chain. Only what you or your squad
defeat counts: a kill by another player neither adds to your chain nor ends it, whatever the family. A chest you get for
an enemy another player defeated beside you is rolled with your chain as it stands. Your own fast travel or fall ends your chain;
following another player's ends it only when it takes you to another area.

While you read the tutorial, only you stand still: the enemies stay in play for the others. If a fight takes you in, you can
move again at once.

## Its records

Kill Chain adds a section to [Feats](feats.md) with two records: the longest chain, and the gold chests dropped at the top
level, opened or not. They count from when the mod first runs with a save, whether Feats is on or off, and the section shows while
both are on. In co-op a gold chest that an enemy of the partner's drops counts too when it is rolled with your chain at the top.

## Limits

- The chain is not saved.
- An enemy that dies without the game counting it for you, such as by a fall, may end your chain when you play alone.
- An enemy the game counts no family for chains only with others of exactly its kind, and doesn't light the counter.

## How it works

Nothing of Kill Chain is in `xcx.exe`. It is a mod like any other, made of parts every mod can use, in the folder
`tools/data/builtin-mods/kill-chain/` ([mod-folders.md](mod-folders.md)):

| Part | What it does |
|---|---|
| `"rules"` in `mod.json` ([mod-logic.md](mod-logic.md)) | count the chain and end it, open the tutorial at 5 in a row |
| `"feats"` there ([mod-logic.md](mod-logic.md#feats)) | the two records |
| `"answers"` there | the points for the game's own roll of a chest's rank, from the length of the chain. The game adds them to the chance of each rank up to 100, and skips the ranks with no chance |
| `main.wasm` ([wasm-mods.md](wasm-mods.md)) | draws the counter. It reads the chain from the rules and changes nothing |
| `"tutorial"` ([tutorials.md](tutorials.md#from-any-mod)) | the four pages, also in System > Gameplay Tips |

All mods together can add 30 points to the chests of an enemy. Kill Chain takes up to 20 of them.

Its cost is too small to measure in the frame time: three starts with the counter up took 3.53 ms a frame on average, and three
without the mod 3.55 ms, at the same spot (RTX 4090, 1440p, no frame limit). Starts of one kind differ by more, up to 0.5 ms.

`main.wasm` is made of the `main.c` beside it, by one exact compiler, so everybody gets the same bytes. After changing `main.c`:

```sh
python tools/wasm_mod/make_ours.py --zig zig           # makes main.wasm, and notes both files in tools/wasm_mod/ours.json
python tools/wasm_mod/make_ours.py --zig zig --check   # makes it again and compares
```

`tests/kill_chain_test.py` fails when one of the two files was changed without the other.
