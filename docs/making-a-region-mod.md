# Making a region mod

A region mod adds a map region of its own to Mira: land, its name on the map and in the region banner, hexagons with a
survey rate and rewards, rows in the map's panels, collection points, a landmark to travel to, a FrontierNav site, an
Enemy Index checkbox, an enemy of its own and its picture on the minimap and the map screen. It ships none of the game's
files: only data rows, tables and files of its own, which the game combines with its own copies and with every other
enabled region mod while it runs.

This guide makes one such mod from start to finish, **Ashen Shoal**: a small island on the open sea west of Primordia.
Each step shows the files the mod ships, whole, or the tool command that writes them with the tool's own output, and
links the reference doc for the details. (Two files of step 9 are the exception: most of their cells are copied from
your own game's data.)

**Everything the mod adds has a name, never a number.** The game finds its regions, sites, rows and flags by number; the
recomp gives every name in the mod a number no other mod has, on each player's computer, when the game starts. A name is
the mod's own: two mods may both have a region called `shoal`.

| Step | The mod ships | Reference |
|---|---|---|
| [1. The mod's folder](#1-the-mods-folder) | `mod.json` | [mod-ids.md](mod-ids.md), [mod-state.md](mod-state.md) |
| [2. The region's rows](#2-the-regions-rows) | data rows as JSON | [regions.md](regions.md), [bdat-merge.md](bdat-merge.md) |
| [3. Hexagons and survey rewards](#3-hexagons-and-survey-rewards) | a table of its own, reward rows | [regions.md](regions.md) |
| [4. Its cells on the region map](#4-its-cells-on-the-region-map) | a paint file | [region-paint.md](region-paint.md) |
| [5. The land](#5-the-land) | map pieces | [map-mods.md](map-mods.md) |
| [6. Collection points](#6-collection-points) | a region set: records as JSON, an item list | [regions.md](regions.md), [placement-files.md](placement-files.md) |
| [7. A landmark and a FrontierNav site](#7-a-landmark-and-a-frontiernav-site) | location rows and boxes, a site row | [mod-ids.md](mod-ids.md), [placement-files.md](placement-files.md) |
| [8. Enemy Index](#8-enemy-index) | one data row | [regions.md](regions.md) |
| [9. An enemy of its own](#9-an-enemy-of-its-own) | enemy rows, a spawn group as JSON | [mod-enemies.md](mod-enemies.md), [placement-files.md](placement-files.md) |
| [10. The minimap and the map screen](#10-the-minimap-and-the-map-screen) | map tiles | [regions.md](regions.md) |
| [11. Where it sits in the lists](#11-where-it-sits-in-the-lists) | `after` in `mod.json` | [regions.md](regions.md) |
| [12. Install and check](#12-install-and-check) | a `mods/<id>/` folder | [installer.md](installer.md) |

## What you need

- A recomp build of the game's 2.0.0 update (the region hooks exist only there), release 0.3.0 or newer, and an
  installed game for testing. Releases 0.2.0 and 0.2.1 have mod regions and names for numbers, but don't make the
  rows' keys (a build from source reports the last release until the next one).
- The recomp's `tools/` folder and Python 3 (`python` below; `py` on Windows, `python3` on many Linux systems).
- For the land (step 5), the game's own copies of the files you compare against, side by side in one folder of your work
  area (`game/` below, no subfolders): the map files `ma9990.wismhd`, `.wismda`, `.winvhe` and `.winvda` (from `map/`)
  and the collision files your map tool changed, `<name>.wihkar` (from `map/mapcoli/`). Unpack them from the game's
  archive (`sts.arh` / `sts.ard`) with an archive tool for the game. The tools read them to find what you changed; none
  of their bytes go into the mod. Also for the land, your own map editor's output (`edits/` below).
- The game's `bdat/common.bdat`, read with a data table tool such as
  [bdat-toolset](https://github.com/RoccoDev/bdat-rs): to copy an enemy's row and Index entry from (step 9), and to look
  up what the game has, such as the labels of an item list (step 6) or a site's free link (step 7). It is in the same
  archive (`sts.arh` / `sts.ard`), whose files have no names in it: [game-data-tables.md](game-data-tables.md) says how
  the archive is laid out and which one this is.
- An editor that saves plain UTF-8, without a byte order mark: a table with one is not read, and older versions of the game don't read
  such a `mod.json` either.

The commands below run from the work folder, with the recomp's `tools/` beside it; the mod is `ashen-shoal/` in the same
folder.

### Names and the numbers that remain

- **Names** (`shoal`, `name/shoal`, `found/crest`) are declared in `mod.json` and used in the mod's files: `"$name"` on
  a row the mod adds, `"@region:shoal"`, `"@row:name/shoal"`, `"@flag:found/crest"` and so on in a cell that points at
  one. What stands before the colon is the kind: `region`, `flag`, `reward`, `row`, `site`, `set` or `label`. The
  slashes are only a habit that keeps related names together. A name is looked up in the mod's own files alone, so it
  never meets another mod's. [mod-ids.md](mod-ids.md) has the rules.
- **Rows nothing points at** need no entry in `mod.json`: `"$key"` gives such a row a name, and that is all. The game's
  tables also have a key in each row (the first column, `ID` in many). The mod never writes one: the recomp makes it
  from the mod's id and the row's `"$name"` or `"$key"`, so no other mod's row has it
  ([mod-ids.md](mod-ids.md), "Row keys"). No two rows of a table have the same name. A location (step 7) and a point's
  item list (step 6) have a label, and the key is made from that.
- **What stays a number** is never an id the mod picked. It is a thing the game has: its field 1501 (Primordia's), its
  region 2 (Primordia too), its FrontierNav site 2, an enemy to copy, an item, a setting. Or it is a place: world
  coordinates (x east, y up, z south, in meters), a cell of a hexagon grid, a map tile's column and row. Two mods may
  use the same thing of the game's; two mods can't use the same place. Heights are the land's own: take them from your
  map (step 5), or on the game's ground from a record the game has near the spot. The sea's surface is at about y -80.

A column is named by its plain name where that is known, else by the game's hash of it, `<8 hex digits>`.

## 1. The mod's folder

`mod.json` names everything the mod adds that the game finds by number. The steps below use these one by one; this is
the finished file:

`ashen-shoal/mod.json`:

```json
{
  "id": "ashen-shoal",
  "version": "1",
  "requires": ["row-keys"],
  "regions": [
    {"name": "shoal", "set": "shoal", "after": "primordia"}
  ],
  "flags": [
    {"name": "found/shoal", "type": 1},
    {"name": "hex/relay/open", "type": 1},
    {"name": "hex/relay/active", "type": 1},
    {"name": "found/crest", "type": 1},
    {"name": "found/relay", "type": 1}
  ],
  "rewards": [
    {"name": "survey/30"},
    {"name": "survey/60"},
    {"name": "survey/100"}
  ],
  "sites": [
    {"name": "relay"}
  ],
  "rows": [
    {"table": "FLD_NameCondition", "name": "cond/shoal"},
    {"table": "<F05B0D47>", "name": "name/shoal"},
    {"table": "<F05B0D47>", "name": "name/crest"},
    {"table": "<F05B0D47>", "name": "name/relay"},
    {"table": "FLD_Location", "name": "loc/crest"},
    {"table": "FLD_Location", "name": "loc/relay"},
    {"table": "FLD_FormationList", "name": "land/crest"},
    {"table": "FLD_FormationList", "name": "land/relay"},
    {"table": "SEG_ProbeList", "name": "probe/relay"},
    {"table": "CHR_EnList", "name": "enemy/evello"},
    {"table": "<23786F1B>", "name": "enemy-name/evello"},
    {"table": "BTL_EnBook", "name": "book/evello"}
  ]
}
```

- **The id** is the mod's folder name in `mods/`: lower case letters, digits, `.`, `_` and `-`. It starts with a letter,
  has at most 63 characters and no `.` at the end, and must be one no other mod has. The other names are free (up to 95
  bytes, no quote or backslash, no space at either end) and only have to differ from the others of their kind; the rows
  of the mod's own tables (step 3) count with `rows`.
- **The region**: every file below says `@region:shoal`. `set` names its region set (step 6; as it is a folder's name it
  follows the id's rule, at most 63 characters and no `.` at the end), `after` its place in the lists (step 11).
- **Flags** (`type` 1 is an on/off flag) **and rewards**: a found place, an opened hexagon, a claimed reward. Their
  state is kept beside the save, not in it, by the mod's id and these names ([mod-state.md](mod-state.md)). So change
  neither the id nor a name once players have the mod: what they found and claimed would be gone.
- **`requires`** keeps the mod from loading on a build that can't make its rows' keys ("Names and the numbers that
  remain", above).
- **The site** is the FrontierNav site of step 7.
- **Rows** are the rows the mod adds to tables of the game's that something points at: `table` is the table's name, or
  its hash where the name isn't known (`<F05B0D47>` is the place names). A row nothing points at needs no entry, and
  neither do the rows of a table of the mod's own.

## 2. The region's rows

Each table of the game's that the mod adds to is a JSON file of only those rows, `"patch": true`, named after the table,
letter case included, under `romfs/bdat/common/` (or `romfs/bdat/<language>/common_ms/` for text). The game merges them
into its data at start-up ([bdat-merge.md](bdat-merge.md), "Tables of only some rows"). A column an added row leaves out
is 0.

**The region list.** The row is the region's: the field it lies in (Primordia's, `zoneNo` 1501, with that field's map,
script and sound settings in the other cells), its name, the condition for showing it, and its discovery flag `flg`,
which the game sets when the party first enters. `"$name"` says which of `mod.json`'s names the row is. The cells
without an explanation here are Primordia's own: every region on its field has the same.

`ashen-shoal/romfs/bdat/common/FLD_FieldNameList.json`:

```json
{
  "patch": true,
  "rows": [
    {"$name": "shoal", "name": "@row:name/shoal", "nameCondition": "@row:cond/shoal", "zoneNo": 1501, "<624D37A7>": "1501", "map": "ma9990", "<4254AA95>": 1, "flg": "@flag:found/shoal", "<0183F0E1>": "cf/ma/ma02", "<00DC74F8>": "cf/map/se_zone1501", "<206A03FE>": 2, "<7F563705>": 1, "script": "fld_1501.sb", "<8A3E66B7>": 3, "<8B7D0C04>": 5, "<D877D87F>": 33, "<A34E7F21>": 20, "<2CC4F780>": 10, "<43774B66>": 100, "<875DEEE6>": 20, "<A9CD7C1F>": 10, "<DABBBDEC>": 100}
  ]
}
```

**When the name shows** (always), naming the name's row:

`ashen-shoal/romfs/bdat/common/FLD_NameCondition.json`:

```json
{
  "patch": true,
  "rows": [
    {"$name": "cond/shoal", "<B5FBED01>": "@row:name/shoal", "<3D6B02F6>": 1, "<798D018C>": "@row:name/shoal"}
  ]
}
```

**The place names**: the region's, and the two places' of step 7. The text tables are per language: `us` is English, and
a mod ships the same file, translated, in each language folder of `bdat/` (`jp`, `fr`, `ge`, `it`, `sp`, `kr`, `cn`,
`tw`). A language it leaves out shows the English name ([bdat-merge.md](bdat-merge.md), "Text in every language").

`ashen-shoal/romfs/bdat/us/common_ms/F05B0D47.json`:

```json
{
  "patch": true,
  "rows": [
    {"$name": "name/shoal", "<554EE944>": 18, "name": "Ashen Shoal"},
    {"$name": "name/crest", "<554EE944>": 18, "name": "Ashfall Crest"},
    {"$name": "name/relay", "<554EE944>": 18, "name": "Shoal Relay"}
  ]
}
```

**The tables the game searches by region.** The map's region names (`<AAB795A6>` 2 is Primordia's continent):

`ashen-shoal/romfs/bdat/common/MNU_ZoneNameConvert.json`:

```json
{
  "patch": true,
  "rows": [
    {"$key": "map-name", "<8C44DF98>": "@region:shoal", "name": "@row:name/shoal", "<AAB795A6>": 2}
  ]
}
```

The weather, Primordia's (its region, 2):

`ashen-shoal/romfs/bdat/common/FLD_WeatherRefer.json`:

```json
{
  "patch": true,
  "rows": [
    {"$key": "weather", "<8C44DF98>": "@region:shoal", "<D4A59A9D>": 2}
  ]
}
```

The ambient sound, a row with no sounds of its own:

`ashen-shoal/romfs/bdat/common/FLD_ZoneEnvSe.json`:

```json
{
  "patch": true,
  "rows": [
    {"$key": "sound", "ZoneID": "@region:shoal"}
  ]
}
```

The map placement: the x and z of the region's label (`<3ADFAA3B>`, `<401C54D5>`), of its name (`<B4083587>`,
`<1B0FAB30>`) and of the base of its hexagon grid (`<C5FB37C0>`, `<6D72234B>`: Primordia's, so step 3's cells line up
with its). `<0451C2BA>` is the continent (1: Primordia) and `<826F32AB>` is 1 for every region on a continent:

`ashen-shoal/romfs/bdat/common/MNU_MapZoneInfo.json`:

```json
{
  "patch": true,
  "rows": [
    {"$key": "map", "zone_id": "@region:shoal", "<3ADFAA3B>": -6330.0, "<401C54D5>": 7830.0, "<C5FB37C0>": -5225.0, "<6D72234B>": 3078.0, "<0451C2BA>": 1, "<826F32AB>": 1, "<B4083587>": -6330.0, "<1B0FAB30>": 7740.0}
  ]
}
```

What each table is for, and what the game does with the region once it finds them: [regions.md](regions.md), "What the
game must find" and "What the game then does".

## 3. Hexagons and survey rewards

A region is a mod region when the game's data has a hexagon table for it. That is a table of the mod's own, so it is
given whole: its columns (`schema`, the layout of the game's `SEG_Terminal` tables) and its rows, every column in each.
Its `"table"` key names it after the region. The file's name is yours, but not the name of a table the game has.

`ashen-shoal/romfs/bdat/common/SEG_TerminalZone-shoal.json`:

```json
{
  "table": "SEG_TerminalZone@region:shoal",
  "schema": [
    {"name": "ID", "type": 9},
    {"name": "<82E1292F>", "type": 4},
    {"name": "<66A25620>", "type": 4},
    {"name": "flg_open", "type": 2},
    {"name": "seg_type", "type": 1},
    {"name": "seg_id", "type": 2},
    {"name": "fieldLoc_id", "type": 2},
    {"name": "<7FB034E7>", "type": 1},
    {"name": "<CE1D0217>", "type": 1},
    {"name": "<174DFD51>", "type": 1},
    {"name": "active_flag", "type": 2}
  ],
  "rows": [
    {"$name": "hex/relay", "<82E1292F>": -3, "<66A25620>": 9, "flg_open": "@flag:hex/relay/open", "seg_type": 1, "seg_id": "@row:probe/relay", "fieldLoc_id": "@row:loc/relay", "<7FB034E7>": 60, "<CE1D0217>": 60, "<174DFD51>": 63, "active_flag": "@flag:hex/relay/active"}
  ]
}
```

- `<82E1292F>` and `<66A25620>` are the hexagon's column and row, both of which may be negative. Columns are 392.5 m
  apart and rows 509.5 m: the center is at x = base x + 392.5 x column, z = base z + 509.5 x row, with 254.75 more to z
  in odd columns. The base is the one `MNU_MapZoneInfo` gives in step 2. A small island needs the one hexagon whose
  center is nearest; a larger one takes a row for each hexagon its land reaches into. Column -3, row 9 is Ashen Shoal's,
  its center at (-6402.5, 7918.25).
- `flg_open` and `active_flag` are the mod's flags that say it is uncovered and active.
- `seg_type` 1 is a FrontierNav site's hexagon: `seg_id` is the site's row of the probe list and `fieldLoc_id` its
  location, both made in step 7. `<7FB034E7>` and `<CE1D0217>` are the level it shows, `<174DFD51>` its drawn borders
  (63: all six). Most of the game's hexagons are of another kind, `seg_type` 2, an ordinary segment: its `seg_id` is a
  row of `SEG_NormalList`, which says what clears it. This guide makes none, so give a first region one site per
  hexagon.
- The rows have no numbers. One that another row points at says `"$name"`, as this one does for the probe list, and
  needs no entry in `mod.json` ([mod-ids.md](mod-ids.md), "Rows of the mod's own tables"). A region holds at most 128.

Two more tables of the region's own are optional, its markers on the Segments tab (`MNU_SegMapInfoZone@region:shoal`)
and probe links into a neighbor's site (`SEG_ProbeListZone@region:shoal`): [regions.md](regions.md).

**Survey rewards**: here credits (`<A6B38080>`) at 30, 60 and 100 percent (`<9B731D66>`). Each names its claimed mark as
one of the mod's rewards.

`ashen-shoal/romfs/bdat/common/SEG_ExploreReward.json`:

```json
{
  "patch": true,
  "rows": [
    {"$key": "survey/30", "zone": "@region:shoal", "<9B731D66>": 30, "<C198C386>": 1, "<9E390E27>": 0, "<C863AF0C>": 0, "<A6B38080>": 50000, "<91C93FAD>": "@reward:survey/30"},
    {"$key": "survey/60", "zone": "@region:shoal", "<9B731D66>": 60, "<C198C386>": 1, "<9E390E27>": 0, "<C863AF0C>": 0, "<A6B38080>": 100000, "<91C93FAD>": "@reward:survey/60"},
    {"$key": "survey/100", "zone": "@region:shoal", "<9B731D66>": 100, "<C198C386>": 1, "<9E390E27>": 0, "<C863AF0C>": 0, "<A6B38080>": 200000, "<91C93FAD>": "@reward:survey/100"}
  ]
}
```

With these the region has its own survey rate, counted in Mira's, a page in the Survey Reward List and a row in Region
Intel and Map Shortcuts. The panels need nothing of the mod's: the recomp adds their rows from the game's own layouts.

## 4. Its cells on the region map

The world's region map, `zone/zone0001.atr`, says which region each 10 m cell of Mira belongs to. The region banner, the
map's header and the survey read it, so the island's cells must say its region.

A **paint file** lists only the mod's cells, as runs, and the game paints every enabled mod's paint onto its own map.
`tools/region_paint.py` writes one from a polygon of world X,Z points (or from a mask image):

```
$ python tools/region_paint.py polygon ashen-shoal/romfs/zone/zone0001/shoal.json --region "@region:shoal" --points "-6500,7700 -6100,7700 -6100,8050 -6500,8050"
1400 cell(s) painted @region:shoal
ashen-shoal/romfs/zone/zone0001/shoal.json: 35 run(s), 1400 cell(s)
$ python tools/region_paint.py info ashen-shoal/romfs/zone/zone0001/shoal.json
1400 cell(s)
  region @region:shoal: 1400 cell(s), ~0.14 km2
  world x -6495..-6105, z 7705..8045 (cell centers)
```

The file holds runs of `[row, col, len, region]`, the region by its name. How mods combine, the cell rule and the
report: [region-paint.md](region-paint.md). Land more than 10 km from Mira's origin is past the region map: paint it
on a chart of the mod's own ([region-paint.md](region-paint.md#past-the-world-map)).

## 5. The land

New ground is entries of the world map's tables and the chunks they point at, collision bodies, and navmesh tiles for
enemies. A mod ships them as **map pieces**, `romfs/map/ma9990.pieces/`, which the game puts together with its own map
at start-up, with every other map mod's pieces ([map-mods.md](map-mods.md)). A region on ground the game has needs none
of this step.

Walkable ground from a heightfield, its collision and navmesh tiles, comes from `tools/ground_builder.py` ([Ground from
a heightfield](map-mods.md#ground-from-a-heightfield)), which makes the pieces itself, with `--draw` the ground the
player sees, and with `--sea` the water round land past the edge of the game's sea (a mod that adds anything below gives
the builder's `nav` and `mapcoli` files, and the lines and file in its `draw` folder through `--place`, to one `make`
with the rest, as [Land far from the middle](map-mods.md#land-far-from-the-middle) shows; for land past 10 km
the builder also writes the lines that section is about). The terrain and props, and anything else, are made with your
own tools, as an edited copy of the map header and of its data file with the new chunks appended past the game's data
(or a folder of just those chunks), and edited collision files.
`tools/map_pieces.py make` turns that into pieces, and `verify` builds the map the way the game will and checks it
against your edit. Each collision file your land touches is one `--coli`:

```
$ python tools/map_pieces.py make ashen-shoal/romfs/map/ma9990.pieces --game game --map edits/ma9990.wismhd edits/map-chunks --nav edits/ma9990.winvhe edits/nav-chunks --coli edits/ma00a_grd.wihkar --coli edits/ma02a_grd.wihkar
mapcoli/ma00a_grd provenance: 1 of 1 added bodies and 1 of 1 mesh headers written from fields; 0 other shapes; 0 game bodies changed
mapcoli/ma00a_grd: 1 bodies added, 0 game bodies changed, 5632 items, 2 pointer fields, 428816 bytes of shapes
mapcoli/ma02a_grd provenance: 1 of 1 added bodies and 1 of 1 mesh headers written from fields; 0 other shapes; 0 game bodies changed
mapcoli/ma02a_grd: 1 bodies added, 0 game bodies changed, 5632 items, 2 pointer fields, 428816 bytes of shapes
ashen-shoal/romfs/map/ma9990.pieces: 44 lines, 22 files, 6205472 bytes of pieces
$ python tools/map_pieces.py verify ashen-shoal/romfs/map/ma9990.pieces --game game --map edits/ma9990.wismhd edits/map-chunks --nav edits/ma9990.winvhe edits/nav-chunks --coli edits/ma00a_grd.wihkar --coli edits/ma02a_grd.wihkar
wismhd: built 474487 bytes, xxh64 52989958a7943dbc; data 962550016 + 2103320 bytes in 4 pieces
winvhe: built 1719744 bytes, xxh64 3947ceddaa31c693; data 141927488 + 3063808 bytes in 16 pieces
mapcoli/ma00a_grd: built 679936 bytes, xxh64 3656a881faec6b68; 1 bodies added, 0 changed
mapcoli/ma02a_grd: built 14641152 bytes, xxh64 556004d0ee3a051c; 1 bodies added, 0 changed
ok: every entry and every piece matches the edited map
```

The island's collision is one body in each of the two collision files its ground lies in. `pieces.txt` names the game
copies the pieces were made against (`made-from`), then the entries the mod changes and the files it brings:

```
xcx-map-pieces 1
# made by tools/map_pieces.py
made-from wismhd 474487 ea4b8f342e148e5c
chunk wismhd terrain 1 52 terrain-1-52.xbc1 8024064
set wismhd terrain 1 12 u32 3318550528
...
made-from winvhe 1719744 cd1db91dcb7cae0f
chunk winvhe tile 925 4 tile-925-4.bin 2048
...
made-from mapcoli/ma00a_grd 182272 1ae1cffdbdf88842
bodies mapcoli/ma00a_grd bodies-ma00a_grd.bin 519172
made-from mapcoli/ma02a_grd 14145536 e02605e8884778cb
bodies mapcoli/ma02a_grd bodies-ma02a_grd.bin 519172
```

The numbers in it are entries of the game's map and offsets, which the tool writes. Pieces hold no region: the island is
Ashen Shoal because of its cells (step 4).

A build that doesn't know a line of the mod's `pieces.txt` leaves out all of that mod's pieces, not just the line: a
`grow`, `place` or `ground` line, or a version 3 bodies file (`make` writes one when the mod changes a game body), needs a build
that knows it. Ashen Shoal has none of them.

**Collision from fields.** `tools/havok_mesh.py` and `tools/havok_tag.py` write collision bodies and mesh
shapes from your triangles, field by field, so new ground carries nothing of a game record; `make` prints a provenance
line per collision file, and `provenance` checks a finished pieces folder:

```
$ python tools/map_pieces.py provenance ashen-shoal/romfs/map/ma9990.pieces --game game
mapcoli/ma00a_grd provenance: 1 of 1 added bodies and 1 of 1 mesh headers written from fields; 0 other shapes; 0 game bodies changed
mapcoli/ma02a_grd provenance: 1 of 1 added bodies and 1 of 1 mesh headers written from fields; 0 other shapes; 0 game bodies changed
ok: 2 bodies file(s), every added body and mesh header written from fields
```

**The navmesh grid.** Enemies find their way, and a map jump finishes loading, only where the navmesh grid has
cells: it covers about 12 km from Mira's center. Land past that to the east or south grows the grid with a
`grow winvhe grid 0` line, which `make --nav` writes when your edited header's grid is bigger. Ashen Shoal lies inside
the game's grid and needs none.

**The game's own models.** A rock, a lamp or a building the game has can stand on the new ground without any model data
in the mod: one `place` line, in a text file given to `make` with `--place`, says which one and where, and can bring its
collision along ([map-mods.md](map-mods.md), "Game models by reference"). The line names the model by its place in the
game's map, a number of the game's and not one the mod picks. Ashen Shoal places none.

## 6. Collection points

Field objects (collection points, treasure boxes, sounds, locations) load per region. A far region gets them from a
**region set** of its own ([regions.md](regions.md), "Region sets"), which the region's entry in `mod.json` names
(`"set": "shoal"`). The set's files are in `romfs/gimmick/@shoal/`, the set's name after an `@`.

The game has no file for a set, so the mod ships records as JSON, in a folder named after the file they would be in. The
collection points' is `arrangement_itempopdata`; the JSON file's own name is yours:

`ashen-shoal/romfs/gimmick/@shoal/arrangement_itempopdata/points.json`:

```json
{
  "records": [
    {"label": "point_1", "x": -6330, "y": 9.5, "z": 7832, "size": [1, 0.1, 0], "kind": 1, "type": 4},
    {"label": "point_2", "x": -6298, "y": 51.2, "z": 7952, "size": [1, 0.1, 0], "kind": 1, "type": 4},
    {"label": "LI_A003", "zone": 1501, "x": -6242, "y": 38.1, "z": 7880, "size": [1, 0.1, 0], "kind": 1, "type": 4},
    {"label": "LI_A004", "zone": 1501, "x": -6290, "y": 40.6, "z": 7896, "size": [1, 0.1, 0], "kind": 1, "type": 4},
    {"label": "LI_A005", "zone": 1501, "x": -6346, "y": 2.6, "z": 7816, "size": [1, 0.1, 0], "kind": 1, "type": 4}
  ]
}
```

Each record gives everything, as there is nothing to copy from ([placement-files.md](placement-files.md), "An empty
base"): its place, its three sizes (the first is the radius its item appears in, here 1 m), and the `kind` and `type` of
a collection point (1 and 4). A record without one of them is refused, and with it every record the mod has for that
file.

What a point gives is the item list row with its label's name. `zone` says whose list: with `1501` it is Primordia's,
and the label must be one of that list's (`LI_A003`). Without `zone` it is the set's own list, and the label is any name
of yours, up to 16 characters. That list is a table of the mod's own, so it is whole, with the columns of the game's
`Litemlist` tables:

`ashen-shoal/romfs/bdat/common/Litemlist-shoal.json`:

```json
{
  "table": "Litemlist@set:shoal",
  "schema": [
    {"name": "ID", "type": 9},
    {"name": "name", "type": 7},
    {"name": "S_FLG_MIN", "type": 2},
    {"name": "S_FLG_MAX", "type": 2},
    {"name": "popTime", "type": 1},
    {"name": "wtrType", "type": 1},
    {"name": "popTimeBits", "type": 1},
    {"name": "wtrTypeBits", "type": 3},
    {"name": "snap", "type": 1},
    {"name": "popNum", "type": 1},
    {"name": "Yrand", "type": 1},
    {"name": "<44F6C2ED>", "type": 1},
    {"name": "<85B80623>", "type": 2},
    {"name": "<225DAE4E>", "type": 1},
    {"name": "<122CCCA6>", "type": 1},
    {"name": "<4B61AEB3>", "type": 2},
    {"name": "<942DE1F2>", "type": 1},
    {"name": "<EE4A9819>", "type": 1},
    {"name": "<4230286A>", "type": 2},
    {"name": "<0455D940>", "type": 1},
    {"name": "<D1751386>", "type": 1},
    {"name": "<D30B330B>", "type": 2},
    {"name": "<11F9319A>", "type": 1},
    {"name": "<C9DB7500>", "type": 1},
    {"name": "<6FB272EB>", "type": 2},
    {"name": "<E4C6331E>", "type": 1},
    {"name": "<98B670BA>", "type": 1},
    {"name": "<B9A17EE5>", "type": 2},
    {"name": "<FED83998>", "type": 1},
    {"name": "<43A6A4CF>", "type": 1},
    {"name": "<AE7B20EC>", "type": 2},
    {"name": "<DB98985E>", "type": 1},
    {"name": "<A9F8DD91>", "type": 1},
    {"name": "<D9F9D575>", "type": 2},
    {"name": "<FB535A24>", "type": 1}
  ],
  "rows": [
    {"name": "point_1", "S_FLG_MIN": 0, "S_FLG_MAX": 65535, "popTime": 0, "wtrType": 0, "popTimeBits": 255, "wtrTypeBits": 268435455, "snap": 1, "popNum": 1, "Yrand": 0, "<44F6C2ED>": 27, "<85B80623>": 11, "<225DAE4E>": 60, "<122CCCA6>": 27, "<4B61AEB3>": 12, "<942DE1F2>": 40, "<EE4A9819>": 0, "<4230286A>": 0, "<0455D940>": 0, "<D1751386>": 0, "<D30B330B>": 0, "<11F9319A>": 0, "<C9DB7500>": 0, "<6FB272EB>": 0, "<E4C6331E>": 0, "<98B670BA>": 0, "<B9A17EE5>": 0, "<FED83998>": 0, "<43A6A4CF>": 0, "<AE7B20EC>": 0, "<DB98985E>": 0, "<A9F8DD91>": 0, "<D9F9D575>": 0, "<FB535A24>": 0},
    {"name": "point_2", "S_FLG_MIN": 0, "S_FLG_MAX": 65535, "popTime": 0, "wtrType": 0, "popTimeBits": 255, "wtrTypeBits": 268435455, "snap": 1, "popNum": 1, "Yrand": 0, "<44F6C2ED>": 27, "<85B80623>": 13, "<225DAE4E>": 100, "<122CCCA6>": 0, "<4B61AEB3>": 0, "<942DE1F2>": 0, "<EE4A9819>": 0, "<4230286A>": 0, "<0455D940>": 0, "<D1751386>": 0, "<D30B330B>": 0, "<11F9319A>": 0, "<C9DB7500>": 0, "<6FB272EB>": 0, "<E4C6331E>": 0, "<98B670BA>": 0, "<B9A17EE5>": 0, "<FED83998>": 0, "<43A6A4CF>": 0, "<AE7B20EC>": 0, "<DB98985E>": 0, "<A9F8DD91>": 0, "<D9F9D575>": 0, "<FB535A24>": 0}
  ]
}
```

`name` holds the label; the list is searched by it, so these rows take no `"$key"`. From `<44F6C2ED>` on come eight
choices of three columns each, in this order: what kind of item (27, a collectible, in all but one of the game's lists;
0 for a choice not used), its row in that kind's table (for 27, `ITM_CollectList`, where the game's collectibles are
rows 1 to 300) and its weight. A pickup gives one choice, and the weights of a row add up to 100. `popNum` is how many
items the point has (1 to 10 in most of the game's). The cells before it say when the point is there (always); copy
them.

**The game's own zones** take records the same way, in the folder of the zone's number
(`romfs/gimmick/1501/arrangement_itempopdata/`): the recomp combines them with the game's copy and every other mod's. A
set's files are the mod's alone, and they are always records: a whole `.gimk` file in a set's folder leaves the mod out,
and so does a set by number, as older mods have it (a `gimmick/<number>/` folder from 20000 to 59999, or an
`FLD_RegionSet` table).

**Collectibles of its own** get a Collectopedia page for the region, after the five continents
([regions.md](regions.md), "What the game then does"): rows of `ITM_CollectList` with `"zoneID": "@region:shoal"`, at
least one and at most 8 in each of the ten categories, their lucky panel, row and region rewards as `collepediareward`
rows with the same `zoneID`, each row named in `mod.json`'s `rows` ([mod-state.md](mod-state.md), "Collectibles"). An
item list gives one as `"@row:<name>"`. Pictures (a banner for the page, one per collectible) are DDS files beside the
RomFS folder ([collectopedia-pictures.md](collectopedia-pictures.md)).

## 7. A landmark and a FrontierNav site

Both are **locations**: a box on the ground that the party walks into, and the rows that say what it is. Ashen Shoal has
a landmark, Ashfall Crest, and a FrontierNav site, Shoal Relay. They share the first four files, a row or record each.

**The locations.** The game ties a location's box to its row by a label, which all mods share, so a mod names that too:
`"@label:loc/crest"`, the name of the location's row behind `@label:`, as the row's `name`
([mod-ids.md](mod-ids.md), "Labels of new locations"). `Loc_type` is 1 for a landmark and 5 for a FrontierNav site,
`reward` a row of the game's discovery rewards (copy that of a game location of the same `Loc_type`: 68 is one of
Primordia's landmarks', 71 its sites'), and `F_spot` the site:

`ashen-shoal/romfs/bdat/common/FLD_Location.json`:

```json
{
  "patch": true,
  "rows": [
    {"$name": "loc/crest", "name": "@label:loc/crest", "Loc_name": "@row:name/crest", "Loc_type": 1, "flg": "@flag:found/crest", "reward": 68},
    {"$name": "loc/relay", "name": "@label:loc/relay", "Loc_name": "@row:name/relay", "Loc_type": 5, "flg": "@flag:found/relay", "reward": 71, "F_spot": "@site:relay"}
  ]
}
```

**Their boxes**, in the region's set. The first two of `size` are the box's reach and its height; a place's `kind` and
`type` are 2 and 5:

`ashen-shoal/romfs/gimmick/@shoal/arrangement_locationdata/places.json`:

```json
{
  "records": [
    {"label": "@label:loc/crest", "x": -6298, "y": 51.2, "z": 7952, "size": [12, 30, 0], "kind": 2, "type": 5},
    {"label": "@label:loc/relay", "x": -6330, "y": 9.5, "z": 7832, "size": [45, 40, 0], "kind": 2, "type": 5}
  ]
}
```

**Their rows of the map's location menu**, which go with the location rows: each says the same `"$name"`, the
location's, and gets the location's number. So this table needs no entry of its own in `mod.json`. `<63497156>` is the
name's row, `<DD60C642>` the flag that opens fast travel (here the discovery flag), `formationId` the landing spot:

`ashen-shoal/romfs/bdat/common/FLD_SkipTravel.json`:

```json
{
  "patch": true,
  "rows": [
    {"$name": "loc/crest", "type": 1, "zone_id": "@region:shoal", "<63497156>": "@row:name/crest", "<DD60C642>": "@flag:found/crest", "formationId": "@row:land/crest", "Loc_type": 1},
    {"$name": "loc/relay", "type": 1, "zone_id": "@region:shoal", "<63497156>": "@row:name/relay", "<DD60C642>": "@flag:found/relay", "formationId": "@row:land/relay", "Loc_type": 5}
  ]
}
```

**Where fast travel lands**: four party members' x, y, z and facing in degrees, a little above the ground:

`ashen-shoal/romfs/bdat/common/FLD_FormationList.json`:

```json
{
  "patch": true,
  "rows": [
    {"$name": "land/crest", "inner1_pos_x": -6294, "inner1_pos_y": 53.7, "inner1_pos_z": 7952, "<48EAB2C3>": 90, "<5A181CA9>": -6293, "<A39E4142>": 53.7, "<6688C419>": 7952, "<DF8FC905>": 90, "<5D833295>": -6292, "<EC5FA31D>": 53.7, "<1A23344F>": 7952, "<B98F55D2>": 90, "<C2362028>": -6291, "<BA060BE2>": 53.7, "<70733B93>": 7952, "<B627F8AD>": 90},
    {"$name": "land/relay", "inner1_pos_x": -6326, "inner1_pos_y": 12.0, "inner1_pos_z": 7832, "<48EAB2C3>": 90, "<5A181CA9>": -6325, "<A39E4142>": 12.0, "<6688C419>": 7832, "<DF8FC905>": 90, "<5D833295>": -6324, "<EC5FA31D>": 12.0, "<1A23344F>": 7832, "<B98F55D2>": 90, "<C2362028>": -6323, "<BA060BE2>": 12.0, "<70733B93>": 7832, "<B627F8AD>": 90}
  ]
}
```

**Their marks on the map screen**: a landmark's (the table `1035774A`), with its name drawn 20 above the icon,

`ashen-shoal/romfs/bdat/common/1035774A.json`:

```json
{
  "patch": true,
  "rows": [
    {"$key": "mark/crest", "<70F37937>": "@row:loc/crest", "<7B2A0557>": -20.0}
  ]
}
```

and a site's (the table `097D1D32`):

`ashen-shoal/romfs/bdat/common/097D1D32.json`:

```json
{
  "patch": true,
  "rows": [
    {"$key": "mark/relay", "<70F37937>": "@row:loc/relay"}
  ]
}
```

That is all a landmark needs. The rest is the site's.

**Its row of the FrontierNav network**: its location, its region, its `type` and its mining, revenue and battle values
(`miranium`, `value`, `battle`). Copy those four and the cells not explained here from a game site you want it to be
like: its sites have types 1 to 4, 250, 350 or 500 miranium, revenue from 400 to 1700, and battle values from 1000 to
3000. `<3791D641>`, `<F14C0AAC>`, `<38E329FD>` and `<D270368A>` are up to four links to other sites. Links go both ways,
so the second row puts the mod's site in a link column of the game's site 2 that is 0 in the game's table (any other
holds a link of the game's, which the mod's would replace). `"$id"` is how a file names a row the game has; this table's
first row is 0. Another mod's link put in the same column goes into the next free one; with all four taken it is left
out, with a line ([mod-ids.md](mod-ids.md), "Putting the numbers in").

`ashen-shoal/romfs/bdat/common/FnetVeinList.json`:

```json
{
  "patch": true,
  "rows": [
    {"$name": "relay", "name": "@row:loc/relay", "zone": "@region:shoal", "type": 2, "miranium": 250, "value": 400, "battle": 1000, "<3791D641>": 2, "offsetY": 150, "access": 10, "<C6721F98>": 1, "<BE82AACE>": 1},
    {"$id": 2, "<F14C0AAC>": "@site:relay"}
  ]
}
```

**Its probe list row**: the site, and the hexagons a probe uncovers there, up to six (`seg_term_id1` and the five
columns after it, `<4CED4973>`, `<91B9540B>`, `<64A7CBE0>`, `<B508259D>` and `<7FB8EAF3>`). Here it is the site's own,
by the name its row has in step 3's table:

`ashen-shoal/romfs/bdat/common/SEG_ProbeList.json`:

```json
{
  "patch": true,
  "rows": [
    {"$name": "probe/relay", "flg_disp": 2, "zone": "@region:shoal", "vein_id": "@site:relay", "seg_term_id1": "@row:hex/relay"}
  ]
}
```

**The install prompt** stands at a sound record with the game's label `Se_FN_01`, at the same point as the site's box:

`ashen-shoal/romfs/gimmick/@shoal/arrangement_sepopdata/relay.json`:

```json
{
  "records": [
    {"label": "Se_FN_01", "x": -6330, "y": 9.5, "z": 7832, "size": [1, 1, 1], "kind": 0, "type": 7}
  ]
}
```

FrontierNav has room for 34 new sites over all mods.

## 8. Enemy Index

A row with the region gives it a checkbox in the Enemy Index filter's "Region Found" section, labeled with its name; it
lists the enemies whose enemy row has that `ZoneID`.

`ashen-shoal/romfs/bdat/common/BTL_EnBookZone.json`:

```json
{
  "patch": true,
  "rows": [
    {"$key": "book-zone", "ZoneID": "@region:shoal"}
  ]
}
```

## 9. An enemy of its own

An enemy kind is three rows of the game's tables: what it is (`CHR_EnList`), its name (the enemy name table,
`23786F1B` by hash) and its Enemy Index entry (`BTL_EnBook`). A spawn group places it
([mod-enemies.md](mod-enemies.md)). Ashen Shoal's is the Cinder Evello. Its `ZoneID` is the region, so its Index entry
says "Region Found: Ashen Shoal" and the region's checkbox (step 8) lists it.

An added row starts with every cell at 0. So it is made from a game enemy it should look, move and fight like, one with
an Index entry of its own, and the cells that make it the mod's are changed. The short way is `"$like": <row id>` in the
row, which copies the game's cells when the game starts, with `"requires": ["row-like"]` in `mod.json`
([mod-enemies.md](mod-enemies.md)). This walkthrough does it the long way, which older builds read too: the mod carries
the cells. Ashen Shoal copies `CHR_EnList`
row 2051 (an evello of Primordia's; the table's first row is 0) and the `BTL_EnBook` row that enemy's `BookID` names
(that table's first row is 1). **The two files marked "copied cells left out" show only the changed cells: put every
other column of the game's row beside them, under the names your data table tool gives, but not its key (`ID`, or
`<DBEA0DF4>`).** A column has either its plain name or its hash, never both, so where the tool prints only hashes, leave
out its `<25EFA387>` (`Name`), `<4F89BA86>` (`ZoneID`), `<E2C06784>` (`BookID`), `<83CFBB4A>` (`LvMin`) and
`<3F5C31B7>` (`LvMax`). A few game rows never spawn in a mod's group: copy one seen spawning
([mod-enemies.md](mod-enemies.md), "Limits").

The enemy, copied cells left out: its name, its region, its Index entry, and the level range the Index shows.

`ashen-shoal/romfs/bdat/common/CHR_EnList.json`:

```json
{
  "patch": true,
  "rows": [
    {"$name": "enemy/evello", "Name": "@row:enemy-name/evello", "ZoneID": "@region:shoal", "BookID": "@row:book/evello", "LvMin": 11, "LvMax": 20}
  ]
}
```

The name (in each language folder, like the place names in step 2):

`ashen-shoal/romfs/bdat/us/common_ms/23786F1B.json`:

```json
{
  "patch": true,
  "rows": [
    {"$name": "enemy-name/evello", "<554EE944>": 19, "<DBAF43F0>": "Cinder Evello"}
  ]
}
```

The Index entry, copied cells left out, which stands for the mod's enemy row:

`ashen-shoal/romfs/bdat/common/BTL_EnBook.json`:

```json
{
  "patch": true,
  "rows": [
    {"$name": "book/evello", "<6AD989F7>": "@row:enemy/evello", "<BEF6C870>": "@row:enemy/evello"}
  ]
}
```

**Where it stands** is a spawn group in a zone's enemy spawn file, Primordia's here: a copy of its group 650 (one that
spawns on its own) with the mod's row (100 is its rate), one enemy, its level and its point. A group's `name` is only
for the log. To copy another group, take one whose word 30 is 0 ([placement-files.md](placement-files.md)).

`ashen-shoal/romfs/gimmick/1501/arrangement_enemypopdata/evello.json`:

```json
{
  "groups": [
    {"name": "evello", "like": 650, "enemies": [["@row:enemy/evello", 100]], "count": 1, "level": [12, 12], "points": [{"x": -3610.0, "y": 14.0, "z": 5815.0}]}
  ]
}
```

That point is on Primordia's ground, not the island: nothing spawns while the party is on a far region's cells, and a
group on them shows only once the party has been on the continent's cells near it, which an island over the sea never
is ([mod-enemies.md](mod-enemies.md), "Where it spawns"). The Cinder Evello is Ashen Shoal's all the same: its Index
entry and the region's checkbox say so.

## 10. The minimap and the map screen

A map tile is named by its place in the map's grid, not by a region. Tiles are 256 x 256 BC7 DDS files with all 9 mips
(87,556 bytes each), drawn and encoded in tools of your choice, in two folders beside `romfs/`:

- **The minimap**: `ashen-shoal/minimap/<col>_<row>.dds`, 2 m a pixel. The tile under (x, z) is column
  `floor((x + 9984) / 512)`, row `floor((z + 9984) / 512)`. The island touches four, `6_34.dds`, `6_35.dds`, `7_34.dds`
  and `7_35.dds`, drawn in the game's minimap color (16, 88, 120) as a faint fill with a stronger coastline.
- **The map screen** (Y): `ashen-shoal/mapscreen/<col>_<row>.dds`, about 4.866 m a pixel (1245.7 m a tile). The tile is
  column `floor((x + 14948) / 1245.7)`, row `floor((z + 13703) / 1245.7)`. The island touches two, `6_17.dds` and
  `7_17.dds`, each painted in full, the island and the sea around it.

A tile over a cell the game has replaces the game's picture there, and of two mods' tiles for one cell the higher mod's
is drawn. Rules and limits: [regions.md](regions.md), "The minimap's picture" and "The map screen".

## 11. Where it sits in the lists

A mod region's row comes after the game's regions in Region Intel, Map Shortcuts, the Survey Reward List, the Segments
tab and the Enemy Index filter. `"after"` (or `"before"`) in the region's entry of `mod.json` puts it next to a game
region or another region instead: Ashen Shoal goes after Primordia (step 1). The names for the continents are
`primordia`, `noctilum`, `oblivia`, `sylvalum` and `cauldros`; regions that name the same neighbor go in the
order of the Load order tab. The names and the rules: [regions.md](regions.md), "Placing a region in the lists".

## 12. Install and check

The finished mod is a folder in the game's `mods/`:

```
mods/
  romfs-enabled.txt          one line: ashen-shoal
  ashen-shoal/
    mod.json
    minimap/                 6_34.dds 6_35.dds 7_34.dds 7_35.dds
    mapscreen/               6_17.dds 7_17.dds
    romfs/
      bdat/common/           097D1D32.json 1035774A.json BTL_EnBook.json BTL_EnBookZone.json CHR_EnList.json
                             FLD_FieldNameList.json FLD_FormationList.json FLD_Location.json FLD_NameCondition.json
                             FLD_SkipTravel.json FLD_WeatherRefer.json FLD_ZoneEnvSe.json FnetVeinList.json
                             Litemlist-shoal.json MNU_MapZoneInfo.json MNU_ZoneNameConvert.json
                             SEG_ExploreReward.json SEG_ProbeList.json SEG_TerminalZone-shoal.json
      bdat/us/common_ms/     23786F1B.json F05B0D47.json (English; other languages show it)
      gimmick/1501/          arrangement_enemypopdata/evello.json
      gimmick/@shoal/        arrangement_itempopdata/points.json arrangement_locationdata/places.json
                             arrangement_sepopdata/relay.json
      map/ma9990.pieces/     pieces.txt and the files it names
      zone/zone0001/         shoal.json
```

Copy the folder into `mods/` whole and add its line to `romfs-enabled.txt` with the game closed, or turn it on in the
Mod Catalog (F1 > **Mods**) and restart the game before playing on. What the mod is made of is read at start-up: its
tables, region, set, map pieces and cells. Until that restart a mod turned on in the catalog is only partly there. A
change to the mod's files likewise applies at the next start.

Setup's **Add archive** and the Mod Catalog's **Install from a file** take an archive's `romfs/` folder and, from beside
it, `mod.json`, `minimap/`, `mapscreen/` and `collectopedia/` ([installer.md](installer.md), "Mods"). Setup up to 0.1.23 unpacks only
`romfs/`: with it, copy the others into `mods/<id>/` by hand.

**Players need 0.3.0 or newer too.** 0.2.0 and 0.2.1 don't load the mod and say `needs row-keys` in their Mods tab,
from the `requires` in `mod.json`. An older release doesn't read that: it uses none of the mod's rows, records or map
pieces. Say so where you publish the mod.

What to look at after a start:

- **The Load order tab** of the Mod Catalog: the mod's line says what the merges did ("not used: 2",
  "map cells: 1400"), and under the list, in **Details for mod authors**, is its region's number and how many flags,
  rewards and rows it was given ([mod-ids.md](mod-ids.md), "How numbers are given"). A line under the mod that starts
  `On, not loaded:` means the whole mod was left out (next section).
- **The reports** in `<profile>/bdat-merge/` (`<profile>` is the game's profile folder, `profile/` beside the executable
  unless `--profile` or `XCX_PROFILE_DIR` names another): one per merged file, every left-out change with its reason
  ([bdat-merge.md](bdat-merge.md), "The report").
- **The log** (`logs/xcx.log`): `map pieces:` lines (what was built, which mod lost which entry), the `regions:` lines,
  a line for every name that got no number and every file left out, and the placement combines (for step 6, once the
  party reaches the island: `no game copy; an empty base`, then `combined from 1 mod`, or `the merge made before` on
  later starts).
- **In the game**: the island's name in the banner and the map's header, its picture on the minimap and on the map
  screen's Map tab, its hexagon on the Segments tab, its row in Region Intel (hold ZL on the map) and Map Shortcuts (X),
  its page in the Survey Reward List, its points; Ashfall Crest's "Landmark Discovered" and its icon; Shoal Relay's
  light pillar, and the prompt to install a data probe a few meters from its middle when the party's leader faces it;
  the region's checkbox in the Enemy Index filter, and the Cinder Evello on Primordia: once defeated, its Index entry
  lists it under Ashen Shoal.

## My mod was left out, why

**The whole mod.** A mod that gives something it adds a number, or a new row a key written by hand, is not loaded at
all: another mod could have picked the same one, and half a region is worse than none. Its page in the catalog
says `On, not loaded: what it adds must go by name alone.`, then one of the lines below; the log has the same line.
A line about a file starts with the file's path. Only the first such file is named, with how many more there are, so
look again after a fix.

| The line | What to do |
|---|---|
| `mod.json: region "shoal": leave "id" out, its name is enough` (or a flag, site or row; `"index"` on a reward, `"refs"` on a row) | Take that key out. |
| `mod.json: region 24 has a number and no name; write {"name": "<name>"}` | Give the region a name. |
| `mod.json: region "harbor": write "game": 20 instead of "id" to take over a game region` | Only for a mod that takes over one of the game's regions ([mod-ids.md](mod-ids.md)). |
| `its table is named by a region's number; write "table": "SEG_TerminalZone@region:<name>"` | Name the table after the region (step 3). |
| `its rows are numbered ("$id"); leave "$id" out and give each row others point at a "$name"` | A table of the mod's own has no row numbers (steps 3 and 6). |
| `adds row 24 by number; give the row a "$name" instead of "$id"` | `"$id"` is for editing a row the game has. Name the row in `mod.json`, or leave `"$id"` out when nothing points at it (step 2). |
| `adds row 24 by number; add rows with "patch": true and "$name"` | The file is a whole copy of the game's table. Ship only your rows (step 2). |
| `row 0, ZoneID: region 24 by number; write "@region:<name>"` (or a flag, reward, FrontierNav site or added row) | Write the name in that cell. Rows count from 0 here, in the file's order; a row with an `"$id"` is named by it. |
| `group 1: added enemy row 4174 by number; write "@row:<name>"` | Write the enemy's name in the spawn group (step 9). Groups count from 1. |
| `run 1: region 24 by number; write "@region:<name>"` | Paint with `--region "@region:<name>"` (step 4). Runs count from 1. |
| `holds region 24 by number; paint it with a paint file (zone/zone0001/<any>.json)` | Ship the paint file, not a copy or a patch of `zone0001.atr` (step 4). |
| `a row for region 24; a region's own objects are its region set's` | Ship no `gimmick/world_info.bin`; use a region set (step 6). |
| `a region set by number (FLD_RegionSet); write "set": "<name>" on its region in mod.json and put the set's files in romfs/gimmick/@<name>/` or `a region set by number (gimmick/20240/)` | Name the set in `mod.json` and rename its folder; the table goes (step 6). |
| `a whole file in a region set; write its records as JSON in arrangement_itempopdata/` | A set's objects are JSON records (step 6). |
| `its table is named by a region set's number; write "table": "Litemlist@set:<name>"` | Name the item list after the set (step 6). |
| `row 0: a new location with its label written by hand ("my_crest"); give the row "$name": "<name>" and "@label:<name>" as its name, leave its key out, and declare that name in mod.json's "rows"` | A location's label is made from its name (step 7). |
| `record 1: a new location with its label written by hand ("my_crest"); write "@label:<name>" and declare the row of that name in mod.json's "rows"` | The same, in the location's box (step 7). Records count from 1. |
| `row 0: a key written by hand ("weather"); write "$key": "<name>" instead` (or `"$name"`, `"$of"` or `leave it out`) | The row has the table's first column (`ID`, or `<8C7DD24D>`), which two mods can fill alike. Write what the line says in its place (step 2); `"$of"` is for a row another mod adds ([mod-ids.md](mod-ids.md), "Rows of another mod"). |
| `adds table 1A2B3C4D in a whole copy; ship the table as JSON` or `adds row 24 of table 1A2B3C4D by number; add rows as JSON, with "patch": true and "$name"` | Ship JSON tables, not a whole `.bdat` file. |

A line on the Load order tab that says `On, not loaded: needs ...` (on the mod's page, `On, not loaded. It needs a newer
XCX Recomp.`) is something else: the mod's `mod.json` has a `requires` list, and this
build lacks what it names ([mod-state.md](mod-state.md), "Mods that need a capability").

The check sees the usual places, not all of them ([mod-ids.md](mod-ids.md), "Only names for what a mod adds"). Of the
cells in this guide it doesn't look at a location's `Loc_name`, the name, flag and landing spot of its menu row, the two
row numbers in the name condition, or the landmark's mark. A number of the mod's own there gets past it and can clash
with another mod all the same. To see which number each name was given, look in `<profile>/mod-ids.txt`. XCX Setup's
Mods tab doesn't make this check: it shows such a mod as on.

**One file.** Other mistakes leave out only the file they are in (a placement record that can't be put on, such as a new
one without its `size`, leaves out all the mod's records for that placement file: step 6), with a `left out` line in the
log and the report, and with the reason on the Load order tab. The rest of the mod loads, and what points into that file
finds nothing, so read these lines with the mod alone before anything else:

| The line has | What to do |
|---|---|
| `it names @row:name/shol, which its mod.json does not declare or which got no number` | Misspelled, or not in `mod.json`. If it is there, the log has a line that starts `mods: ashen-shoal/mod.json:` or `mod ids:` and says why it got none. |
| `mod.json: not readable as JSON` (in the log) | A comma or quote is wrong in `mod.json`, so none of its names are known and every file that uses one is left out. The same happens, with another reason after `mod.json:`, when the id or a name is too long or has a character step 1 doesn't allow. A second entry with the same name, or a bad `set`, is left out alone, with its own line. |
| `$name cond/shol is no row of this table its mod.json names` | The `"$name"` and `mod.json`'s entry differ, or the entry names another `table`. |
| `it names @label:loc/crst, which is not a location (a row of FLD_Location) its mod.json declares` | The label is the location row's name (step 7). |
| `row 0 column offsetY: not a value of its type` | The cell doesn't fit its column: a fraction in a column of whole numbers (`150.0` for `150`), a number where the game has text, or one too large. The file's other rows are left out with it. |
| `row 0: the table has no column LvMaxx` | A column's name is misspelled, or it is one your data table tool made up for a hash it doesn't know: write the hash, `<8 hex digits>`. |
| `row 1: another row has the key made of "weather"; give it another name` | Two rows of the table have one name (`"$key"` or `"$name"`). Very rarely, the row's key is one a row of the game's has; another name helps there too. |
| `row 0: a row with $name is a new row, and its key is one of the table's` | The game row's key was copied with its cells: leave out the first column (`ID`, or its hash; step 8). |
| `no schema or rows` | A file of rows for one of the game's tables without its `"patch": true` (step 2). |
| `no value for column 3` | A table of the mod's own gives every column in every row (steps 3 and 6). Columns count from 0, in the order of `schema`. |
| `the game's file has no such table` | The file is named after a table the game doesn't have: look for a typing mistake in the file's name, letter case included. |
| `$name is for rows of a new table without $id` or `row 0: no $id` | A table of the mod's own without its `"table"` key (steps 3 and 6). Don't add `"$id"`. |

With a second region mod on, a `caveat` line may say that some rows `have other row numbers than in its copy`. Nothing
is lost: it is about rows without a `"$name"`, which the mod points at from nowhere.

![The party walking onto Ashen Shoal, its landmark's name on screen.](images/region-mod-discovered.webp)
*Walking onto Ashen Shoal, at its landmark*

![The map screen showing the example region.](images/region-mod-map.webp)
*The region on the map screen*

## Cost

The mod's files cost what each feature's doc says, mostly once at start-up: the hand-out of numbers (a few
milliseconds), the check that nothing has a number of its own (about 2 ms, and about 10 more to read the game's table
file, since the mod edits a row the game has), the data table merge (cached while the mods stay the same), the region
map's paint (about a tenth of a second, then cached), the map's build from pieces (38 ms for this mod, with its two
collision files), the panels' layouts (1 to 10 ms each, once) and the placement files' combine (about 10 ms per file
when the game first opens it, then cached; [placement-files.md](placement-files.md)). Map tiles are made when the map
first asks for one, mostly 1 to 3 ms each ([regions.md](regions.md), "Cost"). In play, a mod region costs what one of
the game's regions does.

## Limits

What a region mod can't do yet without the game's own content:

- **Land.** The recomp has no tool that makes terrain, props or navmesh from the mod's own models or heights: they come
  from the author's own map tools. Collision can be written from the mod's triangles, and the game's own models can be
  placed by reference (step 5).
- **Enemies on the region's own cells.** Nothing spawns while the party is on a far region's cells, and a region set
  holds no enemy file: a region's enemies stand on a continent's cells (step 9), or on its own cells next to a
  continent's, where they stay once they have spawned while the party was on the continent's cells (a party that
  arrives by a map jump finds none).
- **Places two mods share.** Names keep two mods' things apart, not their ground: where two paint the same cells, draw
  the same map tile or change the same piece of the map, the higher mod's is used there.
- **Names in a whole script.** A talk script the mod ships whole takes no names: it can use the game's flags, but the
  number a mod's own flag is given isn't the same for every player. A file patch of one of the game's scripts can name
  the mod's flags ([file-patches.md](file-patches.md), "Numbers of the mod's own flags").
- **Labels without a name form.** A label the mod adds to one of the game's own zones (a collection point, an NPC, a
  treasure box) is shared by all mods: start it with the mod's id, or a short form
  of it, within its 16 characters. Labels in the region's set
  are the mod's alone.
- **Columns by plain name.** Many columns are known only by their hashes; the cells this guide sets are described in its
  words, and other columns are left as the game or a row of the game's has them.
