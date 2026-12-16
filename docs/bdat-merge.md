# Merging data tables from several mods

Game-file mods change the game's data by shipping a whole `bdat/common.bdat` (and `bdat/<language>/common_ms.bdat`
for text). When two or more enabled mods have the same one (or one mod whose numbers were moved, [mod-ids.md](mod-ids.md)),
the game merges them (`runtime/bdat_merge.c`) instead of
using only the top mod's copy. The merged file and a report of what happened go to `<profile>/bdat-merge/`. The
world's region map is put together the same way from region mods' paint files ([region-paint.md](region-paint.md)).

The merge follows four aims, in this order of weight when they pull apart:

1. **Priority settles like changes.** When two mods change the same thing, the one higher in `romfs-enabled.txt`
   (the F1 Mods tab's **Mod priority** list) wins.
2. **The result holds together.** The aim is not that every mod's every change survives, but that the merged data is
   consistent enough that the game isn't broken.
3. **When a change can't be combined safely, it is left out**, even when priority would allow it. Leaving the game's
   own data (or the other mod's) in place is the default.
4. **Everything that didn't go to plan is reported**: in the game's log, the report file next to the merged file, and
   the Mods tab. The point is understanding what to expect, not necessarily acting on it.

## What a mod changed

First, each content mod's copy gets the numbers it was handed out ([mod-ids.md](mod-ids.md)): its region ids, mod
flags, reward indices and named new rows, which another mod may have picked too, are moved to numbers of its own,
and rows whose number is their row id are put at those ids. What follows compares the copies as they are then.

Each mod's copy is compared with the game's own file, table by table. Tables are matched by their name; rows are
matched as follows.

- **By key.** Most tables (all text tables, and 677 of the 704 tables of `common.bdat` in 2.0.0) start with a hash
  column whose values are unique per row: the row's key. Rows with the same key are the same row wherever they sit.
  Rows left over on both sides that sit between the same matched rows are paired in order when at least half of their
  other cells are equal: a row whose key a mod renamed. What remains is a row the mod removed, or one it added.
- **By row number**, in tables without unique keys. Then a mod may only edit rows in place and add or remove rows at
  the end; a row given another row's key means rows moved, and the table can't be compared row by row.

**Debug names are not changes.** Cells of the debug string type (11) hold the developers' labels, which the game
doesn't use, and mod tools write them back empty. They count as alike whatever they hold: a table that differs only
there is unchanged (the game's own table is used), they don't make rows differ when rows are matched or compared, and
where several mods change a table its rows keep the game's labels. A table only one mod changes is still that mod's
table as it is.

So a mod's change to a table is a set of cell edits, removed rows, added rows and, when its rows come in another
order or rows were removed or added before the end, a new **row layout**. A mod whose table has other columns or
another first row number, or whose rows can't be matched, has an **opaque** change: the table only as a whole.

## How changes combine

Per table:

| Mods changing it | Result |
|---|---|
| none | the game's own table, as it is |
| one | that mod's table, as it is |
| several | the rules below |

- **Opaque changes.** If the top mod changing a table has an opaque change, its table is used whole and the other
  mods' changes to it are left out. A lower mod's opaque change is left out.
- **Row layout.** Of the mods with a new row layout, the top one's is used: its rows, in its order. A lower mod's
  removals and reordering are left out; the rows it added are kept, at the end. A lower mod whose layout is the same
  as the top one's (the same game rows, in the same order, with its added rows in the same places) loses nothing,
  like two mods setting a cell alike, and isn't reported.
- **Removed rows.** A row the layout's mod removed stays removed, unless a higher mod edits it or another mod's
  changes refer to its key. Then it is kept, but only where it doesn't move any other row: a row put back in the
  middle would renumber every row after it, and other tables may point at rows by number. A row that can't be put
  back stays removed, and the edits or references to it are reported.
- **Cells.** On the rows that remain, every mod's cell edits are applied. Where two mods set one cell to different
  values, the higher mod's value is kept.
- **Added rows.** Rows mods add are kept, after the layout's rows. Two mods adding a row with the same key: the
  higher mod's row is kept. Keys stay unique: a renamed or added key that another row already has gives way to the
  higher mod's row, and the lower change is left out. Where the keys the merge makes of two mods' names meet
  ([mod-ids.md](mod-ids.md), "Row keys"), the lower mod's row gets another one, and both rows stay.
- **Row numbers.** Rows that end up at another number than in a mod's own copy are reported for that mod: its other
  tables may point at them by number (text ids, for one). Not for the tables the game searches by a column of
  theirs, their region (`FLD_WeatherRefer`, `FLD_ZoneEnvSe`, `MNU_MapZoneInfo`, `MNU_ZoneNameConvert`,
  `SEG_ExploreReward`) or a location id (the map marks, `097D1D32`), where a row's number means nothing. A row whose id matters is named in its mod's `mod.json` and put at its own id instead.
- **Values two mods' rows share.** Where rows two mods add hold the same value in a column in which each of the game's
  rows has a value of its own (an event flag, a site number), the lower mod gets a caveat: the two may clash there.
- **Spare game rows** that two content mods both take over (a FrontierNav site's rows, a camp slot): the lower mod's
  edits to that row are left out whole ([mod-ids.md](mod-ids.md), "What has no name").

**New tables.** A table that is not in the game's file (a new area's own hexagon list, for one) is kept: from a mod's
full copy whose list is the game's with new tables among it, or from a JSON table that names itself with a `"table"`
key (below). Two mods adding a table of the same name: the higher one's is used, and the lower one's is left out,
unless the two are alike (then nothing is lost, and it is not reported). New tables come after the game's in the
merged file, ordered by name hash. A new table is the mod's own data, so it is always shipped whole. In the report, a
mod's new table that is used counts as one of the tables it changes, and one alike to a higher mod's as one the
higher mod has alike (for "adds nothing" and "partly alike").

A mod whose file has another list of tables (some of the game's tables missing or in another order; new tables alone
don't count) is not merged: if it is the top mod its whole file is used, with the new tables its JSON tables name after
its own tables, by name hash (and the other mods' changes to that file left out), otherwise its changes to that file are
left out. A file that isn't a data table file at all is left out wherever it is, and reported. A mod file that can't be
read from disk (a read error, not its contents) stops that file's merge: the top mod's whole file is used, with the
other mods' changes to it left out, or the game's own copy when the mods have only JSON tables of it, as when the merge
can't be made at all.

## Tables as JSON

Some mods ship only the tables they change, as [bdat-toolset](https://github.com/RoccoDev/bdat-rs) writes them with
`-f json`: one file per table, `bdat/<file>/<table>.json` (for example `bdat/common/ITM_BeaconList.json` for
`bdat/common.bdat`, `bdat/us/common_ms/ITM_BeaconList_ms.json` for the text). Each holds the table's columns
(`schema`: name and type) and its rows (`rows`: `$id` and a value per column). Names are either `<8 hex digits>`, the
hash itself, or the plain name, which hashes (murmur3) to the game's; hash cells are written the same way. The file
name is the table's: its plain name, or for a table known only by its hash the 8 hex digits without brackets
(`1A2B3C4D.json`, as bdat-toolset writes it on every system); `<1A2B3C4D>.json` is read too. A file name of 8 hex
digits is taken as the hash when the game's file has a table with that hash, else hashed like any plain name.

A mod's JSON tables are its copy of just those tables: the mod's full file, or the game's when it has none, gives
the rest, and the result is merged like any other copy. A cell a JSON table leaves as the game has it is not a
change, so options of one mod that change different cells of a table stack, and an option that repeats what another
part already changes adds nothing. The game merges a file whenever an enabled mod has JSON tables for it, also when
that mod is the only one.

A JSON table may name its table with a `"table"` key (a plain name or `<8 hex digits>`). A name the file has (the
mod's full copy, or the game's) stands for that table; any other name makes a new table (above). Its file name must
not be another table's: `SEG_TerminalZone-reef.json` with `"table": "SEG_TerminalZone@region:reef"` is fine,
`SHP_ItemData.json` with `"table": "Other"` is left out ("its file name is another table's").

A JSON table that isn't marked as a table of only some rows (below) must be whole. These leave it out, with the
reason in the report: not valid JSON ("not valid JSON"); no `"schema"` or `"rows"` list ("no schema or rows"); no
columns, no rows, more than 4096 columns or more than 16,777,215 rows ("no columns or no rows"); a column without a
name or a known type ("column N: no name or no known type"); a row without `"$id"` ("row N: no $id"), but in a new
table, where no row has one ([mod-ids.md](mod-ids.md), "Rows of the mod's own tables"); rows not
numbered one after another ("its rows are not numbered one after another"); a row without a value for a column ("row
N: no value for column N"); a value that doesn't fit its column ("not a value of its type"); a `"table"` that is not a
name ("its "table" is not a name"); a file name that is no table of the file, without a `"table"` key ("the game's
file has no such table"); a `"table"` JSON whose file name is another table's ("its file name is another table's");
bytes no table can be read from ("no table can be made of it"). Of two JSON tables of one mod for the same table
("another of its tables is for that table"), or with the same new name ("another of its tables has that name"), the
first by file name is used. If a mod has only JSON tables and none of it can be used, the game gets its own copy.

**Text in every language.** The game reads one text file per run, its language's: `bdat/<folder>/common_ms.bdat`, with
the folder `us` (English), `jp`, `fr`, `ge`, `it`, `sp`, `kr`, `cn` or `tw`. Every copy has the same tables and row ids.
A mod ships each text table in every language folder, translated, at the same rows. Where it leaves a language out, its
English tables of only some rows (`bdat/us/<file>/<table>.json` with `"patch": true`, below) stand in, so its text never
goes missing: when the game opens `bdat/jp/common_ms.bdat`, each such English table of the mod is merged into it unless
the mod has a file of the same name in `bdat/jp/common_ms/` or a whole `bdat/jp/common_ms.bdat`. The rows it names, and
only those, read in English there; an added row gets the id it gets in English. (An `"$of"` row of English text, below,
changes only a row that is English there too.) A whole English table doesn't stand in: it would put English in every row
of that language's table. A translation in a mod of its own names the rows of the mod it translates with `"$of"`
([mod-ids.md](mod-ids.md), "Rows of another mod"), and then wins over its text at any place in the priority list. The
report names each table that stood in, and each that couldn't (below), so a missing translation shows there.

A new location's key and text in rows put on `FLD_Location` may be `"@label:<name>"` ([mod-ids.md](mod-ids.md),
"Labels of new locations"). An integer cell may hold `"@kind:name"`, and the `"table"` key a name ending in one: the
number the mod was given for that name ([mod-ids.md](mod-ids.md)); a name neither its `mod.json` nor a row of its own
new tables has leaves the table out. This holds in tables of only some rows (below) too.

### Tables of only some rows

A mod that ships none of the game's data writes only the rows it adds or changes, with `"patch": true`:

```json
{
  "patch": true,
  "rows": [
    { "$id": 12, "Price": 500 },
    { "$key": "line1", "<554EE944>": 1, "<DBAF43F0>": "A line of our own." }
  ]
}
```

The rows are put on the table the file names (as for a whole JSON table), in the mod's full copy or else the game's:

- a row with `"$id"` changes that row; it keeps its key (a key cell, if it gives one, must be the row's own);
- a row without one, in a table whose first column is a unique hash key, changes the row with the key it gives, or is
  added at the end when the table has no such key (a second row with the same new key changes the added one);
- a row with `"$key"` is added at the end, with a key made of that name and the mod's id
  ([mod-ids.md](mod-ids.md), "Row keys"). In a table whose first column is a hash, an added row gives one of `"$key"`,
  `"$name"` or a key written by hand (a mod with a `mod.json` gives a name: one that writes such a key isn't loaded, but
  for the cases in "Row keys");
- a row with `"$of": "<mod id>/<name>"` changes a row another mod adds, the one it calls by that `"$name"` or `"$key"`
  ([mod-ids.md](mod-ids.md), "Rows of another mod"); it adds nothing;
- in a table of labels (`FLD_Location`, the NPCs, the item lists and others, "Row keys" there), a row without `"$id"` or
  a key changes the row with the label it gives, or is added with a key made of it;
- in any other table, a row without `"$id"` is added at the end;
- a row with `"$name"` is added at the end as the region, site or row of that name its `mod.json` declares, and the
  merge puts it at the number that name was given ([mod-ids.md](mod-ids.md), "Names in place of numbers"); it has no
  `"$id"`, and its key is made as for `"$key"` (one written by hand is no other row's); a site's row (`FnetVeinList`)
  and a location's row (`<D12FB959>`) get that number in the column that holds their own number, whatever the row says
  there;
- a row changes only the cells it names, by column name (plain or `<8 hex digits>`), with values as in a whole JSON
  table; the cells it doesn't name keep the table's values, and an added row's are 0 or the empty string.

The result is the mod's copy of that whole table, merged like any other: rows that repeat the game's values are no
change, and another mod's changes to other cells of the table stack. A table of only some rows has no `"schema"`
(the table's own columns are used) and no `"table"` key (a new table is always whole).

What it can't do: remove rows or change their order (ship the whole table for that), or pick an added row's number.
Added rows come after the table's rows, so their numbers move when a higher mod adds rows to the same table too (see
"Row numbers" above): point at an added row by its key where the game allows it, or give it a `"$name"` its
`mod.json` declares and point at it with `"@row:<name>"` cells. A whole table the game has takes no `"$name"`; a new
table's rows may say one, with no entry in `mod.json` ([mod-ids.md](mod-ids.md), "Rows of the mod's own tables").

These leave the file out, with the reason in the report: `"patch"` neither true nor false ("its "patch" is not true or
false"); a `"table"` key ("a table of only some rows names no table of its own"); a `"schema"` ("a table of only some
rows has no schema"); a file name that is no table of the file ("the game's file has no such table"); no rows ("no
rows"); more than 16,777,215 rows, before or after the added ones ("too many rows"); a row that is not an object ("row N
is not an object"); an `"$id"` that isn't one of the table's rows ("$id is not one of the table's rows"); a row with
`"$id"` and a key cell other than the row's own ("a row with $id keeps its key"); a key that is not a hash ("its key is
not a hash"); an added row without its key in a table whose first column is a hash ("an added row gives the table's
key"); a `"$key"` that can't be one, or whose key another row has, and a row without a label
in a table of labels, and an `"$of"` that can't be one or gives a cell that is the row's own mod's (the line says why);
a column the table doesn't have
("the table has no column ..."); a value that doesn't fit its column ("not a value of its type"); a table over 4 GB
("the table would be too big"); rows no table can be made of ("no table can be made of it").

## The report

Each merge writes `<hash>-<file>.txt` next to the merged file. It lists the mods in priority order, what was merged,
and one line per event:

- **priority**: a value or row two mods both changed, and whose was kept;
- **left out**: a mod's change that wasn't used, and why;
- **caveat**: something used that may not behave as its mod expects (rows renumbered, a removed row kept, rows an older
  mod without a `mod.json` adds by number);
- **adds nothing**: a mod every one of whose changed tables a higher mod has exactly alike (rows, columns and
  values), so turning it off changes nothing: a mod's single pieces under its own whole version, for one. Listed
  after the mods are read and before the tables are merged; not a conflict, and not counted as one;
- **partly alike**: a mod some (not all) of whose changed tables a higher mod has exactly alike: how many of them,
  and which mods. Listed with the adds-nothing lines; not a conflict either;
- **english**: in another language's text file, a table whose rows are a mod's English ones, as the mod has no copy
  of it for that language, or a whole English table that couldn't stand in (above). In the report only: not in the
  log or the Mods tab, and neither an event nor a conflict.
- **patched**: a table in which a mod changes rows other mods add (`"$of"`), how many and whose, and how many English
  ones were not used because that mod has them in the language. In the report and the log, not in the Mods tab, and no
  conflict.

The log has the same lines (the first few of each merge), and the Mods tab shows the counts and the caveats and
left-out changes of this run. In its Mod priority list each mod's row also carries what the merges said about it
("adds nothing", "2 left out", "13/22 tables alike", per file when it has lines in several); selecting that note shows
the mod's own lines from the reports under its row. Every row has a **Turn off** button beside its Up and Down. A mod
turned off and on again (here or in the library) while the game runs goes back where it was; any other mod turned on
goes last, at the lowest priority, and is moved up from here if it should win. That is the rule for a mod turned on
in the game, from the Mod priority list or the library, and the one for any mod manager writing `romfs-enabled.txt`
(XCX Setup still puts a mod it turns on first, until #194). The library's picked mod says where it is in the list
("Priority 2 of 8").

The game reads its data tables only at start-up, so once the mods change while it runs (another order, a mod
turned on or off, or a mod's files updated: their sizes and last-write times count) the Mods tab says the change
applies after a restart and offers **Merge now**: the new list is merged in the background (half the logical
processors, at most 4, below normal priority), its lines and tags are shown as the next start's, and the files land in
the cache with their quick note, so the next start uses them as they are. **Merge automatically when the mods change**
(xcx.ini `bdat_merge_auto`) does the same by itself 1.5 s after the last change. **Revert to the start-up list**
writes the list back as the game started with it, and **Restart now** starts a new copy of the game that waits for
this one to close, then closes it; in the world (a save loaded or a new game started, not at the title screen) it asks
first, since anything since the last save would be lost. The new copy gets the old one's process id in the environment
variable `XCX_RESTART_AFTER` (`rt_restart_game`, `runtime/main.c`) and, before it claims memory, files or the window,
waits up to two minutes for that process to close, then removes the variable so nothing it starts inherits it. If the
old game hasn't closed by then, the new copy says so in a message box and doesn't start, so two games never run on one
save. A second press while the window closes starts nothing more.

To find these changes, mod files are looked at only when the list changes, when the library updates a mod, when a
merge is made ahead, and while the Mods tab is open (one look for all its rows, once a second, four times a second while
a merge runs or is about to); with the menu closed, nothing else touches a mod file after the start-up merges. A mod
updated on disk by another program while the menu is closed is seen the next time the Mods tab opens, or else at the
next start, which merges whatever it finds. This look uses sizes and last-write times only. A start that finds the
cache uses more: each mod file's change time and its identity on its volume, which a copy tool can't carry over, on
the file systems known to keep them (NTFS and ReFS on local drives on Windows, never a network share; ext4, btrfs,
xfs, f2fs, zfs, bcachefs, tmpfs and overlayfs on Linux), and otherwise reads and hashes the mod files. So a copy tool
that keeps a file's size and dates can update a mod without the Mods tab noticing, and the next start still merges it
again.
