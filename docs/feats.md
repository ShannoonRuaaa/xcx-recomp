# Feats

The game's own Achievements leave a lot out: how many Tyrants you have brought down, how far you have traveled, how many
Overdrives you have used. Feats is a record book for those. Each record climbs through four tiers, a card tells you when
you reach one, and a screen in the game's menu shows them all with their dates.

**Feats** is a mod that comes with XCX Recomp, off by default: turn it on in the [Mod Catalog](mod-catalog.md)
(F1 > **Mods** > **Open the Mod Catalog**). It applies at once,
with no restart. With it on, the game's menu has a seventh row under **Intel**, after Achievements: **Feats**.

![The Feats screen: a section of records, each with its number, its tier and a bar to the next.](images/feats-screen.webp)
*Intel > Feats*

![The game's menu with Feats as the last row under Intel.](images/feats-menu.webp)
*Where to open it*

## What it counts

| Record | Counts | The four tiers |
|---|---|---|
| Tyrants slain | every Tyrant the party defeats | 5, 50, 125, 250 |
| Distance traveled | how far you have traveled, on foot, in a Skell and in flight, each also on its own | 50, 500, 2,000 and 5,000 km |
| Overdrives | each Overdrive the character you control starts | 10, 100, 250, 500 |

- A warp or fast travel adds no distance, and neither does getting into or out of a Skell.
- A record never goes down, and a tier once earned stays earned.
- Records belong to a save. A save from before Feats starts at zero, since the game keeps no count to begin from.
- They are counted with the mod off too, in the background. Turn it on later and what you did since is there, with the tiers
  you earned meanwhile marked NEW.

![The card for a tier: 500 km traveled.](images/feats-card.webp)
*The card when a tier is earned*

The card waits for a quiet moment: not over a menu, the map, a cutscene, a movie, or a notice of the game's own
or of a mod.

## Other mods' records

A mod can add a section of its own, with up to eight records, from the rules in its `mod.json` or from a Lua script. Tiers,
dates and cards work the same. The section shows while that mod is on. Remove the mod and its records stay with the save, and
they are back when the mod is.

**Forget this save's data** on the Feats page of the mod catalog empties the whole book, other mods' sections too. On another
mod's page it leaves that mod's records in the book.

For authors: [Mod logic](mod-logic.md#feats) for rules, [Lua mods](lua-mods.md#feats) for scripts, and
[examples/mods/feats-example](../examples/mods/feats-example), a whole small mod.

## Limits

- It needs game version 2.0.0. On another version the mod can't be turned on, and nothing is counted.
- Records are kept beside the save, in `mods/state-<slot>.json` in the save folder, not in the game's own save file. Copying
  only the game's file to another place leaves them behind.
- Distance is measured twice a second as the straight line between two places, so a tight circle comes out a little short.

## How it works

`runtime/feats.c` keeps the records and `runtime/ui/menu.cpp` draws the screen and the card. A feature adds its own section
as a group (`runtime/feats.h`); mods' sections come through `runtime/mod_feats.c`.

- **Tyrants**: the game's own defeat report, hooked in `runtime/game_field.c`. An enemy counts when its row of the game's
  enemy list has the Tyrant flag. In a co-op session only the player's own party's defeats count, the same ones as
  `enemy.defeated.own` ([mod-logic.md](mod-logic.md)); the other players' count in their own games.
- **Distance**: the position of the actor the player drives. A step of more than 125 m between two samples is a warp and is
  left out, as is one from another actor.
- **Overdrives**: the game's table of running Overdrives. A slot that starts to run counts when it is the player's.

The counts are kept through the mod state ([mod-state.md](mod-state.md)) under the owner `feats`, so a save made without
Feats loads as before.

The Intel row is added when the game builds its menu ([menu-rows.md](menu-rows.md)). While the screen is up, the game gets no
input and its menu waits on the list. The screen uses the game's own font and icons, read from the player's files
once Feats or Battle Spoils is on; without them it falls back to the F1 menu's font.
