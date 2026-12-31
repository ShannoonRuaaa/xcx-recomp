# All or nothing

A game-file mod is often several changes that only make sense together: a scene hidden in one file and another put
back in a second, or a table row and the text that names it. When a game update changes one of those files, the merge
and the file patches leave that one change out and use the rest, each with a line in the log. The player gets half a
mod and no idea why.

A mod opts out of that with two keys in its `mod.json` ([mod-state.md](mod-state.md)):

```json
{ "id": "my-mod", "version": "1", "all_or_nothing": true, "game_versions": ["2.0.0"] }
```

- **`all_or_nothing`**: `true` or `false` (the default). With `true`, every file of the mod is checked against the
  game's files before the mod is let in, with the same code that uses it later. If one doesn't fit, none of the mod
  is used at this start. Any other value (`1`, `"true"`) leaves the mod out, with a line saying so.
- **`game_versions`**: the game versions the mod is made for, as `"<major>.<minor>.<patch>"` (`"1.0.1"`, `"2.0.0"`): at
  most 8 of them, each 5 to 11 characters of digits and dots. On another version the mod is not used, and its files
  are not looked at. An empty list, or none, means any version. A value that is not such a list (`"2.0.0"` alone,
  `["2.0"]`, a ninth version) leaves the mod out too, so a mistake there never loads it on a build it wasn't made for.

Each key works without the other. Every built-in mod sets `all_or_nothing` ([builtin-mods.md](builtin-mods.md)).
Builds older than these keys skip them: there the mod is used as any mod is, in part if a file doesn't fit, on any
version.

## What is checked

`runtime/mod_whole.c`, asked by `runtime/romfs_mods.c` each time it builds its map of the mods' files, after the
mod's `requires` and its numbers (`mod_strict.c`):

| Files | Fits when |
|---|---|
| File patches (`<path>.xpatch`, [file-patches.md](file-patches.md)) | the game has the file and the patch was made from this copy of it (`file_patch_apply`) |
| Data tables (`bdat/<file>.bdat`, `bdat/<file>/<table>.json`) | the merge of the mod alone with the game's file leaves none of its changes out (`bdat_merge_check`, the real merge made in memory: nothing written). What its whole tables lack of the game's and can't get back ("its whole table is used without ...", [bdat-merge.md](bdat-merge.md)) is no change of the mod's and doesn't count |
| The region raster and paint files (`zone/zone0001.atr`, `zone/zone0001/*.json`) | the same |
| Placement records (`gimmick/<zone>/arrangement_<x>/*.json`) | each record goes on the game's file (`bdat_gimk_records_json`, `bdat_gimk_apply`) |
| Anything else (whole copies of files) | always |

- A file patch of a data table counts against the mod: data tables are merged, so it would never be used.
- A name its `mod.json` doesn't declare (a misspelled `@row:`), or one that gets no number (the numbers ran out, an
  id a mod higher in the list has), counts against the mod too. While a name it declares can still get its number
  ([mod-ids.md](mod-ids.md): a row named without an id gets one at the first table open; a mod turned on while the
  game runs, at the next start), what the merge leaves out can't be told from that: the mod is let in, with a line in
  the log, and judged at a later look. A mod left out keeps its numbers,
  so the answer doesn't change with them.
- JSON files in a folder for a data file the game doesn't have (`bdat/<a>/<b>/x.json` with no `bdat/<a>/<b>.bdat`)
  count against the mod: the game would never use them.
- Records in a zone the game doesn't have (a mod zone's) have nothing of the game's to miss.
- The mod is checked against the game's own files only. A mod that changes what another mod adds (rows of a table
  that only that mod has) is refused, so such a mod should not ask for all or nothing.
- Two mods changing the same value are settled by priority as always. All or nothing is about the game's files, not
  about other mods.
- Before the game's archive is mounted nothing can be read: the mod is asked again once it is, before the game opens
  any of its files. A check that meets a merge made ahead (while the F1 menu is open) lets the mod in for this look.
- A file that can't be looked at for a reason of the game's (out of memory, the game's copy can't be read) lets the
  mod in, with a line in the log; the merge at the file's open then says what it does.
- A mod with variants ([mod-settings.md](mod-settings.md), "Variants") is checked once with `romfs/` alone and once with
  each variant over it, whether its setting picks it now or not, so picking any one of them later can't make it refuse.
  When two or more hold at this start, they are also checked together over `romfs/`; a clash between them refuses
  the mod and the reason names them ("with variants variants/a and variants/b"). `@setting:` table values are checked
  over every value their field can hold.
- The answer is kept while the mod's files (names, sizes, dates), its `mod.json` and its own numbers stay the same, so
  turning another mod on or off doesn't look at this one again.

## What a refused mod does

- **Nothing of it is used**: its files are not served, its tables are not merged, and its `features` read as off, as
  for a mod whose `requires` is unmet ([mod-state.md](mod-state.md), "Mods that need a capability"). Its numbers stay
  handed out, so no other mod's numbers move.
- **The switch stays on.** That is the player's choice. A build or a mod update that fits again uses it with no clicks.
- **The Load order tab** of the Mod Catalog says it: "On, not applied: all or nothing, and not all of it fits this
  game, so none of it is used." followed by the first file and why (and how many more). **The mod's page** gives that
  file and why, under **Compatibility**. For another game version both say
  "On, not applied: made for game version 1.0.1; this game is 2.0.0".
- **A start notice**: a line in the top left corner once the title screen or the world is up ("Mod Traveling Cook was
  not applied. Its row in Mods in the F1 menu says why."), for 20 seconds or until the F1 menu opens. It
  shows once per build and set of such mods (`mods/mod-notice.txt`, reset when every mod fits again), so the player
  sees it after the update that caused it, not at every start.
- **The log**: `romfs mods: <id> not applied: <reason>`, and `mods: <id> is all or nothing: ...` with how many files
  were looked at and how long it took.
- **XCX Setup** shows the same reason on its Mods tab, from `mods/mod-status.txt`, which the game rewrites at each
  look at the list once a mod is not applied (and keeps up to date from then on): one line per enabled mod,
  tab-separated: its folder, `applied`, `not applied`, `left out` (a requirement, a number, or a `.wasm` or files the
  game is still making ready) or `checking` (waiting
  for the game's archive), and the reason.

## Before a release

`xcx.exe --check-mods` does with the mods what a start does (the built-in mods put in place, numbers handed out and
kept in the profile's `mod-ids.txt`), mounts the game's files and checks every mod that is on and is all or nothing or
names its game versions. It prints one line per mod and exits 1 when one would not be applied. A mod that adds rows by name says "can't
tell" until the game has started once with it on (its rows get their numbers at the first table open); the exit is
then 2. Mods that are off are
not checked: their names get numbers only once they are on. CI has no game files, so this runs on a PC with the game,
for each game version the release supports. A mod with a `.wasm` ([wasm-mods.md](wasm-mods.md)) is checked too: "not applied" when the game refuses
the file, "can't tell" while no library of it was made, which this mode does not do. The same goes for a mod whose files the game makes ([mod-builds.md](mod-builds.md)). A mod's `requires` and numbers are told at
a start.

## Cost

Only mods that ask for it are looked at, and only those with files of the game's to change. A data table is merged once
more for the check: 20 to 150 ms for each of five real table mods (the first is the slowest: the game's file is read
cold). That runs on the thread that looks at the mods list when it changes: at a start, a game thread opening its first
file (which waits for it, so no table is used before its mod is judged); after a switch in the Mod Catalog, the thread that
draws the F1 menu. The answer is kept for the rest of the run, and a start checks again.
