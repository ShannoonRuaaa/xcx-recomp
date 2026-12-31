# Numbers handed out to content mods

A content mod adds things the game finds by number: a map region (its id is a row of `FLD_FieldNameList` and a byte
of the world raster), a mod flag ([mod-state.md](mod-state.md)), a survey reward's claimed index, a FrontierNav site's
number, a new row of a table other tables point at by row id (a place name's text, a name condition, a landing spot,
a location, a probe list row), a region's set of field objects (a folder's number). An author picks such numbers by hand
from the free ones, and two authors who never heard of each other pick the same ones. The data table merge
([bdat-merge.md](bdat-merge.md)) would then take their rows for the same rows and keep one: the second mod's region
loses its name, its rewards or its flags, or both mods share them.

So each mod names those things in its `mod.json`, and the recomp gives every name a number no other enabled mod has.
The mod's files use the names (`"@region:reef"` in a cell, `"$name"` on a row it adds); the game only ever sees
the given numbers. A name can't clash: it is the mod's own. A mod with a `mod.json` that numbers something it adds is
not loaded ("Only names for what a mod adds", below).

## For mod authors

`mod.json` ([mod-state.md](mod-state.md) has the rest of the file):

```json
{
  "id": "ashen-shoal",
  "regions": [ { "name": "shoal", "set": "shoal" }, { "name": "reef", "set": "shoal" } ],
  "flags":   [ { "name": "discovered/reef", "type": 1 } ],
  "rewards": [ { "name": "reef/5" } ],
  "rows":    [ { "table": "FLD_NameCondition", "name": "cond/reef" },
               { "table": "<F05B0D47>", "name": "name/reef" },
               { "table": "<D12FB959>", "name": "loc/relay" },
               { "table": "SEG_ProbeList", "name": "probe/relay" } ],
  "sites":   [ { "name": "relay" } ]
}
```

No entry has a number: the rows the mod's tables add for its regions, sites and rows say `"$name"` ("Names in place
of numbers", below), and its cells say `"@kind:name"`.

- **Regions** (given 24 to 255: past the game's 24 segment slots, ids 0 to 23, and within a byte of the world raster):
  the region's `FLD_FieldNameList` row says `"$name"`, its region-named tables are named
  `"SEG_TerminalZone@region:<name>"` (and the others below), and its world raster cells come from paint files
  ([region-paint.md](region-paint.md)). Ids 80, 90 and 100 are never handed out: the game's zone table
  (`gimmick/world_info.bin`) keys story versions of its zones by them, so a region with one of those ids would load
  that version's placement files. `"after"` or `"before"` (optional) places it in the map's lists next to a game region
  or another region ([regions.md](regions.md), "Placing a region in the lists"). A region of the game's that the mod
  takes over says which: `{ "name": "harbor", "game": 20 }`, a number under 24 (a row of the game's region list,
  [regions.md](regions.md)). It is the mod's land as it is, never handed out or moved, and the mod's files say 20 for it, as
  for anything of the game's, not `@region:harbor`. A `"game"` of 24 or more is left out with a line.
- **Flags** (given 0xC000 to 0xFDFF: 0xFE00 to 0xFEFF are the mod regions' own discovery flags, 0xFE00 + the region id,
  [regions.md](regions.md)) and **rewards** (given 0x8000 to 0xFFFF): used through `@flag:` and `@reward:` cells
  (below).
- **Sites** (given 110 to 143): a FrontierNav site's number is its row of `FnetVeinList`, which the game's FrontierNav
  keeps 144 of (its own sites are rows 0 to 109). The `FnetVeinList` row the mod adds says `"$name"`. Its location row
  and probe list row are `rows` (below).
- **Sets** (given 20000 to 32767): a region set's number, the folder the game opens its placement files in and the
  number its item list is named by ([regions.md](regions.md), "Region sets"). There is no list of them: a region's
  `"set"` names one, and regions of the mod that name the same one share it. Its files are in
  `romfs/gimmick/@<set>/`, and a table is named after it as `"Litemlist@set:<set>"`. Since the name is a folder's too,
  it is lower case letters, digits, `.`, `_` and `-`, a letter first, no `.` last, at most 63 bytes; any other value is
  left out with a line, and the region has no set. The range starts past the game's own folders (its highest is 10000)
  and ends before the rewards and flags, so a set's number in a data table is never taken for one of those.
- **Rows**: a row the mod adds to a table of the game's that other tables point at by row id (not `FLD_FieldNameList` or
  `FnetVeinList`, whose rows are `regions` and `sites`). `table` is the table's name or `<8 hex digits>` (its hash).
  The row says `"$name"`, and cells point at it with `"@row:<name>"`. Rows of a table of the mod's own need no entry
  ("Rows of the mod's own tables", below).
- Names: as in [mod-state.md](mod-state.md) (at most 95 bytes, no quote, backslash or control character), and no
  space at either end. A name is the mod's own: two mods may both have a region called `isle`.

In a JSON table ([bdat-merge.md](bdat-merge.md), "Tables as JSON", a table of only some rows included), an integer
cell may hold **`"@kind:name"`** instead of a number (`"@region:reef"`, `"@flag:discovered/reef"`,
`"@reward:reef/5"`, `"@row:name/reef"`, `"@site:relay"`, `"@set:shoal"`): the number that name was
given. `"@setting:<field>[=<option>]"` is the number of the flag the `mod.json` declares with that text as its
`answer` ([mod-settings.md](mod-settings.md), "Conditions that follow a setting"). A JSON table may also say which
table it is with a **`"table"`** key, the name in which may end in a name of the same kind: `"table": "SEG_TerminalZone@region:reef"` is the table `SEG_TerminalZone26` when `reef` was
given 26. A table named that way that the game doesn't have is a new table of the mod ([bdat-merge.md](bdat-merge.md),
"New tables"). A name neither the mod's `mod.json` nor a row of its own tables (below) has leaves that table out,
with a line.

### Names in place of numbers

In a JSON table of only some rows (`"patch": true`, [bdat-merge.md](bdat-merge.md), "Tables of only some rows"), a row
with **`"$name": "<name>"`** is a row the mod adds: the region (in `FLD_FieldNameList`), the site (in
`FnetVeinList`) or the row of that table its `mod.json` names. The table says which kind. A location
menu row (`<06FBB0CF>`) names the location row (`<D12FB959>`) it goes with. The row goes at the end of the mod's
copy, as an added row does, and the merge puts it at the number its name was given. Such a row has no `$id`, and needs
no key ("Row keys", below). A name no entry of that table declares (or that got no number), a name on two rows, or a
row of a whole table the game has (one without `"patch"`) leaves that table out with a line. A mod whose copy of a table
adds rows, none of them by the name an entry gives, gets a line for that entry.

```json
{ "patch": true, "rows": [
  { "$name": "cond/reef", "<B5FBED01>": "@row:name/reef", "<3D6B02F6>": 1 } ] }
```

### Row keys

Every row of the game's data tables has a key, the hash of a text in its first column (`ID` in many tables, a hash such
as `<8C7DD24D>` in others), and all mods' added rows share them: of two rows with one key the merge keeps the higher
mod's. Other rows don't point at a row by its key, so a mod doesn't write one. The recomp makes it:

- A row with **`"$name"`** leaves the key out. It is made of that name.
- A new row nothing points at (a region's weather, its sound, a survey reward) says **`"$key": "<name>"`**. It needs no
  entry in `mod.json` and gets no number; the name is its own within the table.
- In a **table of labels** the key is made of the label, so the row gives that and no `"$key"`. The label is the column
  `name` (`unionID` in `npc_union`).

```json
{ "patch": true, "rows": [
  { "$key": "weather/reef", "<8C44DF98>": "@region:reef", "<D4A59A9D>": 2 } ] }
```

The key is the game's own hash of **`<mod id>/<name>`**, with the `"id"` of `mod.json`: `"$key": "weather/reef"` in
`ashen-shoal` is the key `"ashen-shoal/weather/reef"` written by hand. The rows of a mod's own new table take both
`"$name"` and `"$key"` too.

**Tables of labels** are those whose rows go with the labels of placement records: `FLD_Location` (below), the NPCs
(`FLD_NpcPopGimmick<zone>`) and `npc_union`, the item lists (`Litemlist<zone>`, a set's `Litemlist@set:<name>`), the
treasure boxes, and the likes of `FLD_SePopList` and `FLD_EventPopList`; `LABEL_TABLES` in `runtime/bdat_merge.c` has
all 63. A row whose label a row of the table has already is that row, edited (the first one, where two rows of the game
share a label; `"$id"` names the other). When two mods add the same label and
neither writes a key, they mean the same row, and the higher one's is kept; only in the tables where the rows without a
label share the key 0 (eleven of them, most NPC tables among them) do both rows stay.

**What leaves the table out**, with a line that says why:

- `"$key"` beside `"$id"`, `"$name"` or the key itself, or in a table of labels;
- one name on two rows of a table of only some rows, or two rows of a new table whose names make one key;
- a name in a mod without a `mod.json`: it has no id to make keys of, and writes them by hand;
- a name in `MNU_GuestNpc`, `EVT_sevwpn` or `EVT_cswpn`: the game finds their rows by the key, the name of a look or of
  a model a cutscene uses, so it is written by hand;
- a key one of the game's rows has. Keys have 32 bits, so two different names can meet: give the row another one. It
  shows on the author's computer as on any other. A new label whose hash is another row's key needs changing too.

When the keys of two mods' `"$name"` or `"$key"` rows meet, the lower mod's row gets another key, with a caveat line,
and both stay. Two mods' different labels that meet go by priority, as one label does.

**A key written by hand** goes by priority: two mods that write the same one mean the same row. So a mod with a
`mod.json` whose added row has one isn't loaded ("Only names for what a mod adds" below), unless the key

- starts with the mod's own id and `/`, written as text: the key `"$key"` makes, so a file written that way for 0.2.0
  still loads (a location goes by its label all the same). The id is the `"id"` in `mod.json`, or the folder's name
  where that gives none;
- is the hash of a text of the same row (its label, for one), or of the label of another row of the file;
- is that of a row the game has: the row is then that one, edited;
- is in `MNU_GuestNpc`, `EVT_sevwpn` or `EVT_cswpn`, or in a table whose keys repeat (27 tables, the landing spots of
  `FLD_FormationList` among them), where no row is taken for another by its key.

A mod made from the region guide that came with 0.2.0 has keys of another form (`ashen_shoal_zone`): take them out, and
name those rows with `"$name"` or `"$key"`. When a mod goes over to names, a row whose key was `<mod id>/<name>` of its
new name keeps it. Any other gets a new key, and a mod that edits the row by the old key no longer finds it. A mod
without a `mod.json` writes its keys by hand, as before. A patch that changes such a mod's rows by their keys has no
names to call them by, so it ships without a `mod.json` too.

Releases 0.2.0 and 0.2.1 don't make keys: they leave a table out when one of its rows has none, so half the mod would be missing.
A mod that uses them says **`"requires": ["row-keys"]`** in its `mod.json` ([mod-state.md](mod-state.md), "Mods that
need a capability"): they then don't load the mod at all, and their Mods tab says what it needs.

### Rows of another mod

A translation or a patch of another mod changes rows that mod adds. It names them as their mod does:
**`"$of": "<mod id>/<name>"`**, with the `"id"` in that mod's `mod.json` and the row's `"$name"` or `"$key"` there. It
is the spelling a region's `"after"` has.

```json
{ "patch": true, "rows": [
  { "$of": "ashen-shoal/name/shoal", "name": "Le Haut-fond cendré" } ] }
```

- The row gets the cells given here and keeps its others; its key, its number and its label stay its mod's. Nothing is
  added.
- These cells win over the row's own mod **whatever the order of the two mods**. When two mods change one cell this way,
  the higher one's value is used, with a priority line. (A higher mod without a `mod.json` that writes the key of a
  `"$key"` row by hand still replaces that row whole, as before.)
- `"@row:<name>"` and the like in these cells are names of the mod that writes them, as in all its files.
- When that mod is off, or adds no row of that name to the table, the row is left out with a line and the rest of the
  file is used. Each table changed this way gets a **patched** line in the report.
- English rows standing in for another language ([bdat-merge.md](bdat-merge.md), "Text in every language") change only
  rows that are English there too: a fix of a mod's English text leaves the mod's own French alone, and gives way to a
  French translation by a third mod.
- A build that doesn't know `"$of"` leaves the whole file out, 0.2.0 and 0.2.1 among them. Such a mod says
  `"requires": ["row-keys"]` too ("Row keys" above), also when it adds no row of its own.

The file is left out, with a line, for an `"$of"` that isn't an id, `/` and a name, names the mod's own row, has no
cells, or stands in a table without `"patch": true`; for `"$id"`, `"$name"` or `"$key"` beside it; and for a cell in the
key column, the label of a table of labels or the column of the row's own number.

A row whose key is written by hand as `<mod id>/<name>` has that name too, unless another row of the table has it; of
several with that key, the first. Any other row without a name, and a row of a table another mod makes itself, can't be
named this way.

### Rows of the mod's own tables

A new table of the mod's own (a region's hexagons, its markers) has no rows of another mod's, so its rows need no entry
in `mod.json` and no number: rows without `"$id"` are numbered from 1, as they stand in the file. A row other rows point
at says `"$name"`, and any integer cell of the mod's JSON tables for the same game file (here `bdat/common.bdat`) can
then say `"@row:<name>"`, whichever of those tables is read first:

```json
{ "table": "SEG_TerminalZone@region:reef",
  "schema": [ ... ],
  "rows": [ { "$key": "hex/1", ... },
            { "$name": "hex/reveal", ... } ] }
```

A name is one name in the whole mod: one that `mod.json` gives a row, or that a table earlier by file name has already,
leaves the later table out with a line. Either every row of a table has a `"$id"` or none has. `"$id"` is for an older
mod, one without a `mod.json` (next).

### Labels of new locations

A location (a landmark, a viewpoint, an area name, a FrontierNav site's place) is tied together by a **label**: its
box in the zone's or set's `arrangement_locationdata` file has it, and its row of `FLD_Location` (`<D12FB959>`) has it
as text (`name`) and, as a hash, as the row's key (`ID`, made of `name`). All mods share those labels, of 16 characters
at most, and two authors can pick the same one. So a new location is named instead: declare its row in `mod.json`'s
`rows`, and say **`"@label:<that row's name>"`** wherever the label goes.

`mod.json`:

```json
"flags": [ { "name": "found/shore", "type": 1 } ],
"rows":  [ { "table": "FLD_Location", "name": "loc/shore" } ]
```

`romfs/bdat/common/FLD_Location.json` (its shown name `Loc_name`, its type `Loc_type` and
the other cells, as a game location's row has them, left out here):

```json
{ "patch": true, "rows": [
  { "$name": "loc/shore", "name": "@label:loc/shore", "flg": "@flag:found/shore" }
] }
```

`romfs/gimmick/1501/arrangement_locationdata/<any name>.json`:

```json
{ "records": [
  { "label": "@label:loc/shore", "x": -6330, "y": 9.5, "z": 7832, "size": [12, 30, 0], "kind": 2, "type": 5 }
] }
```

- The label is made of the mod's id and the name, nothing else: the same on every computer and at every start, so
  nothing records it. It is `L_` and the 64-bit FNV-1a hash of `<mod id>/<name>` in 13 base 32 digits (A-Z, 2-7, the
  highest first): 15 characters, as no label of the game's uses the last of its 16 bytes. `loc/shore` of `ashen-shoal`
  is `L_IKSE2OCFRUBYH`. The log says each one at start.
- Two mods may both have a `loc/shore`. Saves don't hold labels (that a location was found is the flag its `flg`
  names), so a location given another name stays found as long as the flag keeps its own.
- The game finds a location's row by the label's 32-bit hash, so two labels can meet there, rarely (one name in about
  9 million has the key of a game location). Of two mods' named locations with one key the lower mod's is refused, in its
  rows and its boxes; one with the key of a row the table has (a game location's) is refused in the rows, and one with
  the key of a label its location file has in the boxes. Each has a line in the log and on the Load order tab: give the
  location another name. A refused name leaves out all of the mod's `FLD_Location.json`, and of its boxes the JSON file
  that says it (or, for a key the location file has, all its records for that file); boxes it has elsewhere stay and
  find nothing, or with a game location's key that location, until the name is changed.
- A location's `ID` is left out, or the same `@label:` as its `name`.
- `@label:` goes in those two places alone. Anywhere else (a table given whole, another table's text or hash cell, a
  record in a file other than `arrangement_locationdata`) the file is left out with the reason. Nothing else of the
  game's holds a location's label: the map, fast travel, hexagons and FrontierNav find a location by its row id
  (`@row:`). Labels of other things (NPCs, collection points, treasure boxes, sounds and the rest) are
  written as they are: an NPC's begins with the look it has, and the others' belong to other tables.
- A landmark also needs its row of the map's location menu (`FLD_SkipTravel`, with the same `"$name"`) and, for fast
  travel, a landing spot (`FLD_FormationList`) that row names; its icon and name on the map screen are a row of
  `<1035774A>` with the location's id.
- A game location's label stays as the game has it: its row edited by `"$id"`, its key or its `name`, boxes added
  under it.
  A new location's label written by hand leaves a mod with a `mod.json` out ("Only names for what a mod adds"); in a
  mod without one it still works, and two such mods can pick the same one.

### Only names for what a mod adds

A mod with a `mod.json` that gives something it adds a number of its own is **left out whole**: none of its files are
loaded, and a line on its page in the Mod Catalog, on the Load order tab and in the log names the file and what to
write instead (the first such file by name, and how many more). A second mod could have picked the same number, and half a region mod would
be worse than none. `"requires"` ([mod-state.md](mod-state.md), "Mods that need a capability") is looked at first: a mod
whose requirements aren't met says that, and its files aren't read.

| Not loaded | Write instead |
|---|---|
| `mod.json`: `"id"` on a region, flag, site or row, `"index"` on a reward, `"refs"`, a region as a bare number | the `"name"` alone |
| `mod.json`: a region of the game's as `"id": 20` or `20` | `{ "name": "harbor", "game": 20 }` |
| a row past the end of a table of the game's (`"$id"` in JSON, or in a whole copy of the file) | a `"patch"` table's row with `"$name"`, or with `"$key"` when nothing points at it |
| `"$id"` in a table of the mod's own, or such a table in a whole copy of the file | JSON rows without `"$id"`, with `"$name"` where something points at them |
| a table named by a region's number (`SEG_TerminalZone24`) | `"table": "SEG_TerminalZone@region:<name>"` |
| a mod region's id in a region column or a paint file | `"@region:<name>"` |
| a flag from 0xC000 up in a flag column; a reward's mark from 0x8000 up; a site from 110 up; an added row's number in a column that points at rows, or an added enemy's in a spawn group | `"@flag:"`, `"@reward:"`, `"@site:"`, `"@row:"` and the name |
| the world raster (`zone/zone0001.atr`) as a whole copy or a `.xpatch` that holds a mod region's id | paint files ([region-paint.md](region-paint.md)) |
| the zone table (`gimmick/world_info.bin`), whole or patched, with more rows than the game's or a mod region's | the region's set ([regions.md](regions.md), "Region sets") |
| an `FLD_RegionSet` table (`FLD_RegionSet<id>` or `FLD_RegionSet@region:<name>`), as JSON or in a whole copy | `"set": "<name>"` on the region ([regions.md](regions.md), "Region sets") |
| a region set's folder by number, `gimmick/<number>/` from 20000 to 59999 | the set's files in `romfs/gimmick/@<name>/` |
| a whole `.gimk` file, or its `.xpatch`, in a region set's folder (`gimmick/@<set>/`) | its records as JSON ([placement-files.md](placement-files.md)) |
| a set's item list named by its number (`Litemlist20005`) | `"table": "Litemlist@set:<name>"` |
| a new location with its label written by hand: a row put on `FLD_Location` with `"$name"`, or with a key or a `name` the game's table lacks, whose `ID` or `name` is not `"@label:"`; a record of `arrangement_locationdata` with a label that is no location of the game's (in neither the game's file for that zone nor its `FLD_Location`) | for a row, `"$name": "<name>"` and `"@label:<name>"` as its `name`, with no key; for a record, `"@label:<name>"`; the row declared in `mod.json`'s `rows` ("Labels of new locations") |
| a key written by hand on a row added to a table of the game's, but for the cases in "Row keys" | no key on a row with `"$name"` or a label; else `"$name"` where other rows point at it, `"$key": "<name>"` where nothing does; `"$of": "<mod id>/<name>"` for a row another mod adds |

Numbers of things the game has are fine everywhere: rows edited or removed by `"$id"`, the game's
regions, zones (their `gimmick/<zone>/` folders are below 20000), enemies, flags and items, a raster or zone table that
only changes the game's own regions, whole placement files of the game's zones. So are positions and map pieces, which
hold no such numbers, and the game's own location labels.

How a number is told from a value: only columns known to hold that kind are looked at, since the same numbers are
prices, damage and experience elsewhere. The region columns are the ones named `zone`, `ZoneID`, `zoneID` and
`zone_id`; the flag columns are 15 names (`flg`, `flag`, `Flag`, `flg_open`, `active_flag`, `flg_evt_stat`,
`prc_get_flg`, `RefFlag1` to `RefFlag3`, `ClearCheckflg`, `ArrivalCheckflg`, `count_flg`, `UnlockFlag`, `flagname`)
and `flag_index` of `SYS_ClearRewriteFlags` (`STRICT_FLAG_COLS` in `runtime/bdat_merge.c`); the row columns are the
known pointers into `FLD_NameCondition`, the place names, locations, `SEG_ProbeList`, the enemies (`CHR_EnList`),
their names and their Enemy Index entries (`STRICT_REFS` and `ROW_REFS` there). (`S_FLG_MIN` and the like hold how far
the story is, not a flag.) A number in a column not listed is not noticed, and stays what the mod wrote.

The check reads the mod's data tables, paint files and records once when the enabled mods change (at start, or on the
frame of a click that turns one on or off). A mod with only names costs about 2 ms with its map pieces. The game's own table file
is read too when a mod has rows with a `"$id"`, numbers in a column that points at rows, or a whole copy (about 10 ms
for a whole `common.bdat`), and when a row of `FLD_Location` without `"$id"` or `"$name"` has a key or a `name` written
by hand. The same goes for a row of any table with a key by hand that the row alone doesn't settle (for a text table,
the language's file): about 1 ms for each such JSON file. A zone's location file of the game's is read when the mod's
records for it have a label written by hand, and the game's `FLD_Location` when that file lacks it.
Before the game has mounted its files such a mod can't be told yet: it is looked at again as soon as they are there,
before any data table is served.

**A mod without a `mod.json`** (one made before all this, or for other loaders) is never left out for its numbers or
keys. When it adds rows to the game's tables by number, the merge report and the Load order tab have a caveat saying how many
and where: another such mod may add its own under the same numbers.

## How numbers are given

- A name keeps the number it was given at an earlier start for as long as no other mod holds it, also while its mod
  is off. So the numbers stay the same from one start to the next, a save made with a mod finds its regions where they
  were, and adding a new mod never moves another mod's numbers.
- Then the rest get the first free number of their kind, in load order among names new to the records.
- A row is numbered from where its table ends: past the game's rows and past every row an enabled mod
  adds to that table without declaring rows of it (a mod without a `mod.json`, such as one with a whole copy of the
  file, whose rows keep their ids). Before the first data table is merged (at start-up, or for a merge made ahead),
  the files those rows' tables belong to (the files of the mods' JSON tables of them, and for a text table the same
  file in every language a mod has a copy of) are read for where each table ends; a table ends at the largest of
  those, and every waiting row is handed out from there in load order; the log says where each table's rows
  start. A table's cells may name a row of another file (a region's row names its place name's text), so all of them
  are numbered before any is merged. That read costs one pass over those files (the game's copy and each mod's) on the
  first data table open, and is not made when no row waits. From then on the number is recorded like any other:
  a mod turned on later that adds more rows there doesn't move it (its own rows move instead, as the merge's caveat
  says). The text tables of every language share the number.
- A set never gets a number that an enabled older mod uses for a set it numbered (a `gimmick/<number>/` folder in its
  files), and one given such a number before that mod was turned on gets another, with a line.
- A name a mod that is on no longer declares (renamed, or taken out) gives its number back.
- The numbers are kept in `<profile>/mod-ids.txt`, one line per name: kind, table (rows), number, mod, name. When a
  kind runs out, or the file would pass 16384 records, the oldest names of mods that are off give theirs back. A line
  that doesn't read as a record (a hand edit, a damaged file), or holds a number outside its kind's range, is ignored,
  and the file as it was is kept as `mod-ids.txt.bad` before it is written again; a line of a kind a later build adds
  is kept as it is; a file that is there but can't be read is never written over.
- The log has a line for a name that got no number. The Mod Catalog's Load order tab lists, under the mods, the names
  that got none in orange, and under **Details for mod authors** each content mod's regions and how many numbers it
  was given (for the mods the game started with, until you change which mods are on or their order).

## Putting the numbers in

Before anything is compared, in each mod's copy of each data table:

- `@kind:name` cells and `"table"` names get their numbers;
- a region's `FLD_FieldNameList` row, a site's `FnetVeinList` row and every row a `mod.json` names are put at the row
  id they were given. Such a table grows, in the game's copy and in every mod's, by rows up to the highest id given; a
  row no enabled mod has is a copy of a placeholder (for `FLD_FieldNameList`, the game's unused region 20; for
  `FnetVeinList`, the game's unused site 47 with no location and the gap's own number; for locations and their menu
  rows, the game's unused camp slot `CAMP_1501_10`; else the table's last row) with
  a key of its own. Different mods' rows are then edits of different rows, and combine as such;
- a FrontierNav site of the game's that mods link their sites to (the game's links go both ways, so a mod puts its
  site in a free link column of the game site's row too): every mod's added links go into the free link columns, the
  game's links staying in theirs, higher priority first; a link that no longer fits (four per site) is left out with a
  line. Two mods linking to the same game site then both keep their links.

In a file patch ([file-patches.md](file-patches.md), "Numbers of the mod's own flags"), a script for example, each
`@flag:name` gets its number when the game opens the file.

### What has no name

- **Spare game rows** (an unused site, location, vein or probe list row of the game's, a camp slot) that an older mod
  takes over instead of adding its own: they are not handed out. When two content mods edit the same such row, the
  lower one's edits to that row are left out whole, so no site is half one mod's and half the other's (a "left out"
  line). A mod that adds its sites (`sites` and `rows`, above) needs none.
- **Other values the game keeps one of per row** (an event flag of the game's own range, a site number): when rows two
  mods add share such a value in a column where every one of the game's rows has a value of its own, the lower mod
  gets a caveat line naming it.
- New rows a `mod.json` doesn't name are added at the end; when that gives them other row ids than in the
  mod's copy, the merge's caveat says so.

## Cost

- At start, and again only when the mods change (the mod loader's rebuild): each enabled mod's `mod.json` is read by
  the hand-out and by the mod state (one reader, two reads), and the records file is read, and written when a number
  was given. A few milliseconds.
- The rewrite runs inside the merge of a data table some content mod changes; a merge found in the cache (the numbers
  given and the mods' ids are part of its key) costs nothing more.

## Limits

- Region ids are a byte: 24 to 255, less 80, 90 and 100, which the game's zone table keys story versions of its zones
  by (229 regions over all mods). The panels list as many as [regions.md](regions.md) says.
- A build from before sets by name ignores a region's `"set"`: the region is there, with no field objects of its own.
- FrontierNav sites: 34 over all mods (110 to 143). The game's FrontierNav keeps its sites in a fixed list of 144; a
  site row past it is not loaded, and a network link to one stops the game at start-up.
- A gap row (a number of a mod that is off) is a live copy of a game row with a key of its own: a table the game walks
  as a list (rather than by row id) sees it as one more entry, a copy of the one it was copied from. A hexagon gap is a
  copy of its region's last hexagon (the same cell and flags): it draws and opens with it, and the survey rate doesn't
  change. A row number far past a table's end means as many gap rows in every copy of it; past 1024 the merge report
  has a caveat line.
- Only data tables, the paint files of the world raster and of a chart past it, and placement records take names, and
  file patches those of flags ([file-patches.md](file-patches.md), "Numbers of the mod's own flags"). A whole script, a
  model, a map file or a whole placement file of a game zone (an added enemy in a spawn group) that holds such a number
  keeps it, and the check for numbers doesn't look in them. The same holds for a label: a whole location file of a game
  zone with labels of its own is not looked at (the location's row in `FLD_Location` is), nor is a spare row of the
  game's given another key or label in a whole copy. A set's item list is told by its spelled name (`Litemlist20005`),
  not by its hash as a file name.
- XCX Setup's Mods tab doesn't make this check: it shows a mod left out for its numbers or keys as on.
- A flag or row number in a column the check doesn't list is not noticed ("Only names for what a mod adds").
- A mod without a `mod.json` may still number its region sets (`FLD_RegionSet<id>`, a `gimmick/<number>/` folder,
  [regions.md](regions.md)): such a set is never moved, and two such mods that pick the same number share it. What the
  hand-out sees of a numbered one is its folder: a `Litemlist<number>` table of such a mod with a number from 20000 to
  32767 and no such folder may meet the list of a set that was given the number.
- A row gets no number, with a line, when no JSON table of the mods holds its table or its file could
  not be read. Ends are kept for at most 256 tables at once, and at most 64 files are read for them; past either, the
  rest get no number, with a line.
- A build from before names in place of numbers drops the records of these names (it reads such a `mod.json` entry as
  one it can't use). Back on this build they are handed out again, and a region or site may then
  get another number than before.
- One `mod.json` declares at most 4096 names, and the enabled mods' rows at most 251 tables; past either, the
  rest get no number, with a line. A row name is one name across tables (`@row:` names no table).
- The records file is per profile (per game folder). A save copied to another computer with another records file may
  meet other numbers for mods that were set up there in another order. The mod state keeps what it holds by name, so it
  follows: flags, rewards and FrontierNav sites ([mod-state.md](mod-state.md)).
