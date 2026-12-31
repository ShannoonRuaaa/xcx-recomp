# Enemies of a mod's own

An enemy kind is a few rows in the game's data tables: what it is, its name, and its entry in the Enemy Index. Where
it stands is a spawn group in a zone's enemy spawn file. A mod gives a region an enemy of its own, listed under the
region in the Enemy Index, with JSON tables of only the rows it adds ([bdat-merge.md](bdat-merge.md), "Tables as
JSON"), a spawn group as placement JSON ([placement-files.md](placement-files.md)) and row numbers handed out by name
([mod-ids.md](mod-ids.md)). It ships none of the game's files.

A game enemy needs none of this to be placed: a spawn group may name any row of the enemy table. It then stays the
game's enemy, listed under the region its own row names. To be listed as a mod region's, an enemy needs a row of the
mod's own.

## The rows

| Table | One row per | Ids |
|---|---|---|
| `CHR_EnList` (`bdat/common.bdat`) | enemy kind | from 0; the game's are 0 to 4173 |
| `23786F1B` (`bdat/<language>/common_ms.bdat`), the enemy name table, by hash | name | from 1; the game's are 1 to 3084 |
| `BTL_EnBook` (`bdat/common.bdat`) | Enemy Index entry | from 1; the game's are 1 to 1451 |

Ids are those of the 2.0.0 update's data. A mod never writes the ids of the rows it adds, nor their keys (the first
column, `ID` or `8C7DD24D`): the recomp makes both from the row's `"$name"` ([mod-ids.md](mod-ids.md), "Row keys"). When
the cells of a game row are copied, its key is left out.

**`CHR_EnList`**: an added row's cells start at 0. `"$like": <row id>` ([bdat-merge.md](bdat-merge.md), "Tables of only
some rows") starts it as a copy of a game enemy it should look, move and fight like, so the mod ships none of the game's
cells; its `mod.json` then says `"requires": ["row-like"]` ([mod-state.md](mod-state.md)), as an older build leaves the
file out. Take one that has an Enemy Index entry of its own (a `BookID` other than 0; most of the game's rows have 0), and
change these:

- `Name`: the row of the enemy name table.
- `ZoneID`: the region it belongs to. Its Enemy Index entry shows that region's name as "Region Found", and the
  region's checkbox in the filter lists it ([regions.md](regions.md)). For a mod region, `@region:<name>`.
- `BookID`: its `BTL_EnBook` row. An enemy whose `BookID` is another enemy's entry gets no entry of its own.
- `LvMin` and `LvMax`: the level range the Enemy Index shows. The level it has in the field is its spawn group's, or
  the row's own where the group's level is 0.

Other cells worth knowing: `PopParamID` (a `CHR_EnPopParam` row: the hours it appears in, which the Enemy Index shows as
its time, and the weather), `DropTableID` (what it drops), `Flag(Named)` (1: a tyrant, with the unique frame on its
name bar), `ScaleMin` and `ScaleMax` (its size), `Exp`. The rest (its stats, look, behavior and sounds) are rows of
other tables; a copied row keeps the game enemy's.

**The enemy name table**: three columns, all by hash: `8C7DD24D` the row's key, `554EE944` (19 in every row of the
game's), `DBAF43F0` the name. The game has one copy per language, in nine folders: `us` (English), `jp`, `fr`, `ge`,
`it`, `sp`, `kr`, `cn` and `tw`. A mod adds the row to every one of them, with the name translated and the
same `"$name"` in each. A language folder the mod leaves out gets the English row ([bdat-merge.md](bdat-merge.md),
"Text in every language"), so the name is never missing, but it reads in English there.

**`BTL_EnBook`**: copy the entry of the game enemy the row was copied from (its `BookID`) and change:

- `6AD989F7`: the enemy row the entry stands for: its name, region, level range and time come from that row.
- `BEF6C870`: a second enemy row of the entry (in 1434 of the game's 1451 entries the same as `6AD989F7`); give it the
  same row.

Its columns `8368E084`, `AC2B1CC4`, `4AB6CD19`, `136E9B3A`, `1F2ABD52` and `3368613A` are the materials the entry
lists under "Materials Dropped" (0: none). An entry appears in the Enemy Index once the player has fought its enemy.

**`BTL_EnBookZone`**: the region's own row, which gives it its checkbox in the filter ([regions.md](regions.md)).

![The Enemy Index filter with a mod region's checkbox ticked.](images/mod-enemies-filter.webp)
*Enemy Index filter: the mod region ticked*

![The Enemy Index listing the mod's enemy under its region.](images/mod-enemies-listed.webp)
*Its enemy listed under the region*

## Names and numbers

The mod's `mod.json` names each added row ([mod-ids.md](mod-ids.md)); the row itself says `"$name"`, and the cells that
point at it say `@row:<name>`:

```json
"rows": [
  { "table": "CHR_EnList", "name": "enemy/evello" },
  { "table": "<23786F1B>", "name": "enemy-name/evello" },
  { "table": "BTL_EnBook", "name": "book/evello" }
]
```

`romfs/bdat/common/CHR_EnList.json` (the cells copied from a game enemy are left out here):

```json
{
  "patch": true,
  "rows": [
    { "$name": "enemy/evello", "Name": "@row:enemy-name/evello", "ZoneID": "@region:shoal",
      "BookID": "@row:book/evello", "LvMin": 11, "LvMax": 20 }
  ]
}
```

`romfs/bdat/us/common_ms/23786F1B.json`, and the same file, translated, in each other language folder
(`bdat/jp/common_ms/23786F1B.json` and so on):

```json
{
  "patch": true,
  "rows": [
    { "$name": "enemy-name/evello", "<554EE944>": 19, "<DBAF43F0>": "Cinder Evello" }
  ]
}
```

`romfs/bdat/common/BTL_EnBook.json` (the copied cells left out):

```json
{
  "patch": true,
  "rows": [
    { "$name": "book/evello", "<6AD989F7>": "@row:enemy/evello", "<BEF6C870>": "@row:enemy/evello" }
  ]
}
```

The spawn group, in the zone's enemy spawn file (`romfs/gimmick/1501/arrangement_enemypopdata/<any>.json` for
Primordia's), copies a group of that file that spawns on its own (word 30 at 0) and names the row:

```json
{
  "groups": [
    { "name": "evello", "like": 650, "enemies": [["@row:enemy/evello", 100]],
      "count": 1, "level": [12, 12],
      "points": [ { "x": -3610.0, "y": 14.0, "z": 5815.0 } ] }
  ]
}
```

Two mods that each add enemies get rows of their own: their numbers are handed out by name and the cells that say
`@row:` follow them.

When a file is left out (a JSON table that can't be used, or a name its `mod.json` doesn't declare, with the reason in
the merge report), the numbers its names were given still stand, so the cells of the mod's other files that point at its
rows point past the table's end (or at a gap row, when another mod's rows come after): a spawn group at an enemy row
that isn't there, a `BookID` or `Name` that isn't there. Check the merge report and the Load order tab with the mod alone
before relying on it.

## Where it spawns

A zone's spawn groups spawn while the party is in the region whose field objects loaded that zone's files: Primordia's
groups (`gimmick/1501`) while the party is on the cells of region 2 in the world's region map. While the party is on a
far region's cells, none of them spawn, the game's own groups included, with a region set or without one (tried on
regions 24 and 25), and the same holds on the open sea's region 1. A region set holds no enemy file
([regions.md](regions.md), "Region sets").

What spawned while the party was in the continent's region stays when the party then walks onto a far region's cells, so
a group whose points lie on the region's own cells has its enemies there when the party comes from the continent's cells
near them. A party that arrives on the region's cells by other means (a map jump, a warp) finds none until it has been
on the continent's cells near them. A region's own enemy is the region's all the same: its Enemy Index entry names the
region, and the region's checkbox lists it.

## Cost

Nothing at run time beyond the merges: the rows go through the data tables' merge at start and the group through the
placement files' combine when the game first opens Primordia's spawn file (about 10 ms per file,
[placement-files.md](placement-files.md)). Both are cached and run again only when the enabled mods or their files
change; a change to a mod's enemies takes effect at the next start. No hook of its own: the game reads the rows and the
group as it reads its own.

## Limits

- Where it spawns, above: nothing spawns while the party is on a far region's cells.
- An added row starts at 0 in every cell it doesn't give, and most cells are known only by their hashes: start from a
  game enemy's row (`"$like"`, with `"requires": ["row-like"]`) and change the cells above.
- A copied row takes the game row's fate: a few game rows never spawn in a group of a mod's, for reasons not known yet;
  copy a row seen spawning in a mod's group.
- When a mod is off and a mod with higher numbers in the same table is on, the off mod's numbers become gap rows:
  copies of the table's last row ([mod-ids.md](mod-ids.md)). Nothing places a `CHR_EnList` gap row, but a `BTL_EnBook`
  gap row is a copy of the game's last Enemy Index entry, standing for the same enemy; whether the Enemy Index then
  lists that enemy twice is not known.
