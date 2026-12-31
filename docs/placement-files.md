# Placement files: several mods in one zone

`gimmick/<zone>/arrangement_*.gimk` say where things stand in a zone: location boxes (`locationdata`), NPCs
(`npcpopdata`), collection points (`itempopdata`), enemy spawn points and their groups (`enemypopdata`), treasure,
FrontierNav sounds and more. A mod may ship such a file whole, or only its own records as JSON, without the game's
file. When two or more enabled mods change the same placement file, or one ships JSON records for it, the recomp
combines them onto the game's copy (`runtime/gimk_merge.c`): two mods that each add enemies or collection points to
Primordia can both be on.

The combined file and a report go to `<profile>/bdat-merge/`, next to the merged data tables
([bdat-merge.md](bdat-merge.md)), and the Mod Catalog's **Load order** tab and the log say what was left out.

## The file

Every placement file has the same layout: a 16-byte `SPT ` header, a `GIMK` section of 56-byte records, then a label
section (its own magic, the same 16-byte header) of fixed-size entries.

| Offset in a record | What |
|---|---|
| +0 | u32: a script id in the enemy spawn file (the number a story script asks for), an instance id in the sound file; 0 in most others |
| +4 | u32: an id some of the game's records carry; 0 in most |
| +8 | x, y, z (floats) |
| +20 | rx, ry, rz: rotation (floats, radians) |
| +32 | three sizes (floats): a box's extent, a collection point's radius (its item appears somewhere in it), a spawn area |
| +44 | u32 type, the same for every record of a file |
| +48 | u32 kind |
| +52 | u32: the index of the record's label |

Several records may share a label (the boxes of one location). The labels are what the data tables find: a location
row's key is the hash of its label's name, a collection point's items are its label's row of `Litemlist<zone>`.

| File | Label entry |
|---|---|
| most (location, sound, treasure, door, event, effect, map object, ...) | 16 bytes: a name |
| `npcpopdata`, `itempopdata` | 20 bytes: a name, then the zone number |
| `enemypopdata` | 152 bytes: a spawn group (38 words): words 0 to 5 three (enemy row, rate) pairs, word 6 how many spawn, words 12 and 13 the lowest and highest level (0: the enemy row's own), word 30 1 when a story script spawns the group, the rest distances and switches |

## Records as JSON

A mod writes only its own records, as JSON files in a folder named after the file:
`romfs/gimmick/<zone>/arrangement_<x>/<any name>.json`. For example
`romfs/gimmick/1501/arrangement_itempopdata/mymod.json` for Primordia's collection points. Any number of files; each
mod's are read in name order.

```json
{
  "records": [
    { "label": "mymod_pt01", "x": -4412.5, "y": -11.0, "z": 7013.7, "ry": 0.785, "size": [5, 0.1, 0], "kind": 2 },
    { "label": "LI_A002", "size": 8.0 }
  ]
}
```

Records by label, for files whose labels are names (all but the enemy spawn file):

- A label the file has: its records get the fields the object gives (all of them, or the `"index"`-th, from 0).
- Another label is added, with a record placed as given (`x`, `y` and `z` are needed). The record is a copy of the
  file's record `"like"` (its number in the file, from 0; the file's last record if not given) for everything the
  object doesn't give, with +0 and +4 cleared (so no story script finds it). The new label's entry is the file's last
  one with the name put in (a 20-byte entry keeps its zone). Another object with that label adds another record
  under it.
- Fields: `x`, `y`, `z`; `rx`, `ry`, `rz`; `size` (one number: the first size; a list of three: all of them);
  `kind` (the u32 at +48); `type` (the u32 at +44); `like`; `index`; `zone` (below). A key it doesn't know is an
  error, so a typo doesn't pass unseen. Positions, rotations and sizes are numbers a 32-bit float holds; `kind`,
  `type` and `zone` are whole numbers from 0; a label is 1 to 16 printable ASCII characters, or in the location file
  (`arrangement_locationdata`) `"@label:<name>"` for a new location the mod's `mod.json` names
  ([mod-ids.md](mod-ids.md), "Labels of new locations"). There a label written by hand that is no location of the
  game's leaves a mod with a `mod.json` out ([mod-ids.md](mod-ids.md), "Only names for what a mod adds").

`zone` is for a new label in the NPC and collection point files, whose 20-byte labels end in a zone: the zone whose
list the label is a row of (`Litemlist<zone>` for a collection point's items). Without it a new label keeps the
zone of the entry it copies, or in a file with no labels gets the number of the file's folder. It is refused on a
label the file has (its zone stays), in a file of 16-byte labels, and on a later record of a new label that gives
another zone than the label has.

Spawn groups, for the enemy spawn file (`arrangement_enemypopdata/<any>.json`):

```json
{
  "groups": [
    { "name": "shelf_pack", "like": 120, "enemies": [[2051, 100], ["@row:ice_drifter", 50]],
      "count": 2, "level": [60, 63],
      "points": [ { "x": -4400.0, "y": -11.0, "z": 7010.0, "ry": 1.2 },
                  { "x": -4405.0, "y": -11.0, "z": 7016.0, "size": [6, 1, 6] } ] }
  ]
}
```

- `like` (needed in a file that has groups; a group without it there leaves out its JSON file, with a line): the
  game's group the new one is a copy of, by its number in the file (from 0). Its other words (spawn and despawn
  distances, switches) are kept; pick a group that behaves as yours should. Word 30 of a group is 1 for a group that
  waits for a story script to spawn it, and 0 for one that may spawn on its own. Copy a group with word 30 at 0, or
  set it with `"words": {"30": 0}`. A point's +0 doesn't gate spawning.
- `enemies`: one to three `[row, rate]` pairs (the others cleared). A row is the enemy table's row number, or
  `"@row:<name>"` for a row the mod adds and names in its `mod.json` ([mod-ids.md](mod-ids.md); the rows an enemy of
  a mod's own needs are in [mod-enemies.md](mod-enemies.md)).
- `count` (word 6), `level` (`[lowest, highest]`, words 12 and 13), `words` (any other word by its number:
  `{"15": 6}`, a whole number from 0 written as it is).
- `points` (at least one): where it spawns, each a copy of the `like` group's first point (or of the record `"like"`
  names) with +0 and +4 cleared and the fields given; `x`, `y` and `z` are needed.
- `name` (up to 32 characters) is only for the lines.

Records by label are refused in the enemy spawn file, and groups in the others, with the reason. A JSON file that
can't be used (not valid JSON, a key it doesn't know) is left out, with a line that names it and says why; the mod's
other files are still read. Records that can't be put on (a new label without a position, an `"index"` its label
doesn't have, a `like` past the file's end) leave out all of that mod's records, with a line; its whole copy, if it
ships one, is still combined, and so is every other mod's.

### An empty base (mod zones, region sets)

A zone a mod adds, and a mod region's own set ([regions.md](regions.md), "Region sets"), have no game files, so their
maker gives an empty one in place of the game's copy (`bdat_gimk_empty`), for whenever a combine runs (one mod's JSON
records, or two mods' whole copies): the 'SPT ' header, a GIMK section with no records and a label section of the file's
magic with no entries. Its entry size comes from the magic: 20 for 'GMNP' and 'GMIP', 152 for 'GMEP', 16 for the others.
JSON records go on it as on any other file, but with nothing to copy a new record is the fields given on zeros, so it
needs `x`, `y`, `z`, `size` as a list of three, `kind` and `type`; one without them is refused with the reason. A new
label is its name on zeros; a 20-byte one then carries the zone, the number of the file's `gimmick/<zone>` folder, at
+16, unless the record gives `zone`. In a region set that number is the set's: its collection points
give `zone` (the zone whose item list their labels are rows of), or the mod adds a list of the set's own,
`Litemlist@set:<set>` ([regions.md](regions.md), "Region sets"). A spawn group in an enemy spawn file with no groups
starts as zeros; it needs `enemies` and `count` (`like` is not given), and its points need the same fields as a new
record. Zeros are not enough for it to appear: word 30 at 0 is needed but its other words matter too, and a group of
zeros never spawns. Give it the words a self-spawning field group has, for example those of an ordinary group of
Primordia's: `"words": {"7": 2, "11": 1, "15": 4, "29": 1, "36": 1}` (word 15 is 6, 8 or 10 in many groups). What each
of these words does on its own is not known yet. The same holds for the points of a group in an enemy spawn file that
has groups but no records: with no point to copy they are the fields given on zeros. A mod with a `mod.json`
gives a region set only records, in the folder of the set's name: a whole `.gimk` file in `gimmick/@<set>/`, or a set's
folder by number (`gimmick/<number>/`, 20000 to 59999), leaves the mod out ([mod-ids.md](mod-ids.md), "Only names for
what a mod adds").

A base with no records is not numbered (see "How copies combine"), so the instance ids (+0) of a mod zone's sound
file are kept as given, never renumbered: a whole copy gives each of its records an id of its own, or none (0) in
all of them. JSON records clear +0, so on an empty base they all get 0.

A file the game doesn't have is combined onto the base its folder's maker gives for it
(`bdat_merge_add_gimk_base`; the log says "no game copy; an empty base"): an empty file of the kind's layout, its
labels' magic giving their size. The region sets give one for the four kinds a set holds, in the folder of every set
a region names; the list has room for other makers of new folders. Any other file the game doesn't have is not
combined. Two mods' whole copies of such a file combine onto the base, so every label of each is kept (as
labels a mod adds); a sound file's ids are then kept as each copy gives them. When such a file has no mod's whole
copy and can't be combined (every record refused, a JSON file that can't be read, the combined file can't be
written), the base itself is served, with the reason in the log and on the Load order tab: no objects of that kind, rather than
a file the game was told exists and can't open. Only when the base can't be written to the profile either is the file
missing.

## How copies combine

Each mod's JSON records are put on its whole copy if it ships one, else on the game's, and that is the mod's copy.
When two or more enabled mods have a copy, or one has JSON records, the copies are combined label by label, as the
data tables are row by row:

- A game label (matched by its place in the file, which a mod keeps) that one mod changes (its entry, or any of the
  game's records under it moved, edited or removed) is that mod's. Two mods changing the same one: the higher keeps
  it whole, the lower's changes to it are left out (a line), never half of each.
- Records a mod only adds under a game label (every FrontierNav site's sound is under one label) are additions:
  every mod's are kept, after the game's.
- Labels a mod adds are its own. Two mods adding the very same label with the same records: one copy. A name (16
  or 20-byte entries) added by two mods with other records: the higher one's, and a line. A spawn group is not a
  name: two alike groups with other points are both kept.
- A copy that is not the game's layout (another label size, or fewer labels than the game's file) is left out
  whole, with a line.
- The game's records stay in the game's order. Where a mod removes some of a label's records, that label keeps fewer
  and the records after them move up; records mods add come after the game's. In a file whose records are all
  numbered (the sound file), an added record whose number another has gets a free one, in the records' order. A file
  with no records (an empty base) is not numbered: a mod zone's sound file keeps the ids its copies give.

A single mod's whole copy, with no JSON, is used as it is. When nothing can be combined (the game's file can't be
read, a mod's file can't be read, no copy is left, the profile can't be written), the highest mod's whole copy is
used, else the game's own (a file the game lacks: its empty base, see "An empty base"), and the log and the Load order tab
say why.

## Cost

Only for a placement file two or more enabled mods ship, or one ships JSON records for: at its first open after a
change of the mod list, on the game's loader thread during a map load, the files are read, put together and kept in
the cache. About 10 ms per file from the open to the cached file written, an enemy spawn file of about 1800 records
included. A later start finds the cached file by its quick key without reading the mods' files.
Placement files have a lock of their own: a map load doesn't wait for a data table merge made ahead (at most a
moment, while the mod list itself is read).

## Limits

- A file patch (`<file>.xpatch`, [file-patches.md](file-patches.md)) of a placement file is used as for any other file
  while the file is not combined. Once a mod has records for it or two mods have it whole, the combine works from the
  whole copies and the records, and the patch is not used, even when the combine fails: the log names such patches
  when the mod list is read, and Setup lists one beside its own package's records with the files the game lacks. Ship
  such changes as records instead.
- The game's labels are matched by their place in the file: a whole copy with fewer labels than the game's is
  left out, and one that inserts a label instead of appending changes every later one, so the other mods' changes
  to those are left out.
- Labels a mod adds are matched by name. A new location's can be made for it (`"@label:<name>"`, above); the others
  authors pick: start yours with your mod's id. Two mods adding the same name clash, and the higher one's is kept, as
  is its row in most tables of labels ([mod-ids.md](mod-ids.md), "Row keys").
- Numbers inside a whole copy's records or entries (an enemy row in a spawn group) are not moved; in JSON, name your
  own enemy rows with `"@row:<name>"`.
- A zone loads only the placement files its entry in `gimmick/world_info.bin` names: records for a kind of file a
  zone doesn't load (warp points in Primordia, say) are combined but never read by the game.
- A combined file holds at most 65535 records and 65535 labels (the counts are 16-bit). JSON records are checked
  against that before they are put on, counting each object as one that might add a record and a label, so a file
  very near the limit may be refused although the result would fit.
- What a new label does in the game also needs its data rows: an NPC's row in the zone's NPC table, a collection
  point's row of `Litemlist<zone>`, a location's row. Those are tables of only some rows
  ([bdat-merge.md](bdat-merge.md)), but for a region set's own item list, which is a new table
  ([regions.md](regions.md), "Region sets").
