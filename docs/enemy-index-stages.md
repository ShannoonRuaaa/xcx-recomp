# Enemy Index entries that fill in by defeats

**Classic: Enemy Index** is a mod that comes with XCX Recomp, off by default: turn it on in the [Mod Catalog](mod-catalog.md)
(F1 > **Mods** > **Open the Mod Catalog**).

In the original release, an enemy's Enemy Index entry filled in as you fought it. The Definitive Edition shows
everything as soon as a fight starts. A mod can bring the steps back by naming the runtime's `enemy-index-stages`
feature. Without such a mod, the Enemy Index is the Definitive Edition's.

## What it does

| After | An ordinary enemy's entry shows |
|---|---|
| meeting it | name, picture, classification, category, level, region, wins and losses, the species text |
| 1 defeat | EXP, max HP, the extra description some entries have |
| 2 defeats | the other stats, the resistances |
| 3 defeats | time, weather, materials |

A Tyrant's or a boss's entry is complete after one defeat. These are the original's numbers; the mod's settings offer
others ("Settings" below). A field that is still to be earned shows the game's own
"???".

The game has counted defeats for every entry all along, so an existing save starts from what it has earned.

![An Enemy Index entry after one defeat: EXP and max HP are shown, time, weather, materials and the other stats are ???.](images/enemy-index-stages.webp)
*An ordinary enemy's entry after one defeat, both pages*

## The mod

It comes with XCX Recomp as the included mod **Classic: Enemy Index** ([builtin-mods.md](builtin-mods.md)), off at
first: you turn it on in the mod catalog (F1, **Mods**), under the category Classic. XCX Setup installs its folder
([mod-folders.md](mod-folders.md)). What switches the feature on is its `mod.json`, in short:

```json
{
  "id": "classic.enemy-index",
  "version": "1.0.0",
  "features": ["enemy-index-stages"],
  "options": {"enemy-index-stages": {"enemies": "@setting:enemies", "tyrants": "@setting:tyrants"}}
}
```

Switching it while the game runs applies to the next entry picked. It changes none of the game's files. Any other
mod may name the feature too; its `mod.json` is enough, without a `romfs/` folder.

## Settings

The mod's page has two settings, **Defeats for normal enemies** and **Defeats for Tyrants**, with the same choices:

| Choice | EXP, max HP | Other stats, resistances | Time, weather, materials | |
|---|---|---|---|---|
| 1 | 1 | 1 | 1 | the default for Tyrants |
| 1 / 2 / 3 | 1 | 2 | 3 | the default for normal enemies |
| 1 / 3 / 10 | 1 | 3 | 10 | |

- A change applies to the next entry picked and loses nothing: entries go by the defeats the game has counted, and the
  game goes on counting past the highest number, whatever the choice.
- Story bosses and the other special entries (enemies the game sets apart for missions, one Tyrant among them) have no
  setting and take one defeat. Most of them can't be fought again, so a higher number could leave an entry unfinished
  for good.

The feature reads the choices as its options `enemies` and `tyrants` ([mod-flag-answers.md](mod-flag-answers.md),
"Options for features"): 0, 1 or 2, in the order of the table above. Without an option, or with another number, the
default holds.

## Other numbers

The default numbers are the game's own, in the table `BTL_EnBookOpen` (`bdat/common.bdat`), which the Definitive
Edition still has but doesn't use. Row 1 is for ordinary enemies, row 2 for Tyrants and row 3 for bosses and the other special
entries. Each cell is the number of defeats a field asks for:

| Column | Field |
|---|---|
| `oLv` | level |
| `oPlace` | region |
| `oExp` | EXP |
| `oTime`, `oWeather` | time, weather |
| `oHp` | max HP |
| `oKMei`, `oKakuto` | melee accuracy, melee attack |
| `oSMei`, `oSyageki` | ranged accuracy, ranged attack |
| `oSen`, `oEva` | potential, evasion |
| `oResist` | the six resistances |

Materials have no column: they come with the last of these fields. A mod changes the numbers with a table of only some
rows ([bdat-merge.md](bdat-merge.md)), `romfs/bdat/common/BTL_EnBookOpen.json`, in a mod of its own: a file added to
the included mod's folder is gone the next time XCX Setup runs, which puts our mods' folders back as they were released.
This one asks for 3 and 10 defeats in place of 2 and 3:

```json
{
  "patch": true,
  "rows": [
    { "$id": 1, "oKMei": 3, "oKakuto": 3, "oSMei": 3, "oSyageki": 3, "oSen": 3, "oEva": 3, "oResist": 3,
      "oTime": 10, "oWeather": 10 }
  ]
}
```

A change to the table applies after a restart of the game. It counts while the kind's setting is at its default; another
choice there has numbers of its own, for every field but level and region.

## How it works

The info pane is drawn by one function, page by page. After each of the first two pages `runtime/enemy_index.c` reads
the entry's defeats and the table's numbers (or the setting's, when it isn't at its default) and puts "???" over the
fields that aren't earned yet. The save's own data
isn't changed (the mod only has its empty section in the [mod state file](mod-state.md)), so turning the mod off brings
every entry back in full, and turning it on again changes nothing that was counted.

The feature costs nothing until an entry is picked in the Enemy Index, then up to about 90 short calls into the game,
once for that entry.

## Limits

- Sorting the list by EXP and filtering it by weather use the real values, also for entries that don't show them yet.
- The extra description always asks for one defeat: that step is the game's own, and no number or setting changes it.
- The table's other columns have no effect.
- With the mod state off (`mod_state = 0`) the feature is off too, also when the mod catalog shows the mod as on.
- The table's numbers go up to 255.
- Game version 2.0.0 only.
