# Mod state

A game-file mod (`mods/<id>/romfs/`, [installer.md](installer.md)) can add content that has to remember things: an
event that happened, a place found, a survey reward taken. The game keeps such things as flags and marks in its save,
but every flag and mark in the save already means something to the game. A mod that borrowed some would clash with
another mod borrowing the same ones, could run out, and would leave values in the save that the game without the mod
reads as its own.

So the recomp gives mods their own flags and survey reward marks, and keeps them in a file of their own next to each
save slot, never in the game's save data. A save made with mods loads the same without them, and the mods' progress is
still there when they are turned on again.

## For mod authors

- **Flags:** every flag id from `0xC000` (49152) to `0xFFFE`, of any flag type, belongs to mods. Use them in your
  tables, by name (`"@flag:<name>"`), wherever the game takes a flag id (a condition, a discovery flag, an event
  flag). The game's own data uses ids up to about 41200, and `0xFFFF` is the game's "no flag". A mod flag keeps the value it was set to as a whole 32-bit
  number, whatever its type.
- **Survey rewards:** a `SEG_ExploreReward` row whose `flag_index` is `0x8000` (32768) or more keeps its claimed mark
  in the mod state. The game's rows use 1 to 260.
- **mod.json**, at the top of the mod's folder (`mods/<id>/mod.json`, next to `romfs/`; in an archive, beside its
  `romfs/` folder, where Setup and the Mod Catalog take it from: [installer.md](installer.md)), names what the mod
  uses:

  ```json
  {
    "id": "ashen-shoal",
    "version": "1",
    "regions": [ { "name": "shoal", "set": "shoal" }, { "name": "reef" } ],
    "flags":   [ { "name": "discovered/reef", "type": 1 } ],
    "rewards": [ { "name": "reef/5" } ]
  }
  ```

  The recomp gives every region, flag and reward a number of its own ([mod-ids.md](mod-ids.md)), and the mod's tables
  use the names: `@flag:` and `@reward:` cells, `"$name"` rows. A number of the mod's own here (`id`, `index`) leaves
  the whole mod out ([mod-ids.md](mod-ids.md), "Only names for what a mod adds"). A Collectopedia row gets its number
  before the first data table is merged; its marks are kept by name from then on. The state is stored by mod id and
  name, so a later version of the mod keeps the player's progress as long as the names stay. `mod.json` may also name
  new rows and FrontierNav sites (`rows`, `sites`, [mod-ids.md](mod-ids.md)), and a region of the game's it takes over
  (`"game": 20`). `requires` names what the build must have for the mod to load ("Mods that need a capability" below).
  `all_or_nothing` and `game_versions` make the mod load whole or not at all, and only on the game builds it names
  ([mod-all-or-nothing.md](mod-all-or-nothing.md)).
  `id` defaults to the folder's name; like folder ids it is lower case letters, digits, `.`, `_` and `-`, at most 63
  bytes. Pick `author.mod` (`techno.ice-shelf`) for a new mod, so it doesn't share a folder and its saved values with
  another author's mod; a published mod keeps the ID it has. Names are at most 95 bytes, with no quote, backslash or
  control character (UTF-8 is fine). `regions` lists the map regions that are the mod's own land (see "Leaving a mod's land"), up to 16, by the numbers they were given; a
  region's `set` names the region set its field objects are in ([regions.md](regions.md), "Region sets"), of which the
  mod state keeps nothing. `type` is the game's flag type (the first argument of its flag test). A flag with an
  `answer` is answered by the runtime and never stored ([mod-flag-answers.md](mod-flag-answers.md)). A mod.json that breaks
  a rule, or isn't JSON (nested at most 32 deep), is left out with a log line; its saved state is kept.
- A name declared twice in one mod: the second is left out, with a log line. A `mod.json` with regions as names needs a
  build with the hand-out: an older one reads it as not JSON and uses none of it. An older build skips rows and sites,
  and leaves out, one by one, flags and rewards, which have no number. Flags and rewards in the mods' ranges that no
  enabled mod declares still work and are kept, under the owner `_undeclared`.
- `saves_need` says which saves need the mod ("Saves that need a mod" below).
- The mod state never changes the game's own flags or marks.

## The file

`<save folder>/mods/state-<slot>.json`, one per save slot (`gamedata01` to `gamedata03`, and `gamedataa` for the
autosave). Right before the save's Commit the recomp writes the file of each slot the game wrote, into the save's
working copy, so it is committed, backed up and copied with the save itself. It records the save's time; when the
game loads a slot, the file is used only once the loaded game holds that same time. A file left from an older save in
that slot (one made without the recomp, or with mod state off) is never applied.

The file is JSON with keys in a fixed order: `format` (1), `mods` (one section per mod: `flags`, `rewards`,
`version`, and `values` when there are some), `needs` (when the save needs a mod), `player`, `save_time`, `sites` (when there are some), `slot`, any
top-level parts this version doesn't know, `written_by`, and a `checksum`: FNV-1a 64-bit, as 16 hex digits, over every
byte before the line that holds it. A file whose checksum doesn't match (a hand edit voids it), or whose `format` is newer
than this version writes, is not used; the log says so. It stays in place until a save is made in that slot: then it is
renamed to `state-<slot>.json.bad`, so it is never overwritten.

## Rules

- **Mods that are off.** A mod that is off keeps its section of the file as it was: it is copied into every later
  file, so turning the mod on again brings its progress back. This also holds when mods are switched while the game
  runs (the recomp follows the enabled mods as the file loader reads `mods/romfs-enabled.txt`, and a mod updated in
  place has its `mod.json` read again). Top-level parts of the file this version doesn't know are kept as they are;
  inside a mod's section only `flags`, `rewards`, `values` and `version` are kept.
- **Loads.** A slot's state replaces the one in memory when the slot is loaded. The save and load screens read every
  slot whole to list them; such a read changes nothing: the file of another save never matches the game's save time, and
  the save in play is read again from its file only when it is loaded again (from the title screen or the in-game menu's
  Load; that drops what wasn't saved, as the game does). The title screen reads every slot too, and Continue loads the
  newest save, which need not be in the slot read last: of the slots read there, the one whose file has the save time the
  game holds is the one applied. A save loaded without a state file starts empty: when the game
  holds a save time the state isn't for, with no save being written and no load waiting for its file, for two seconds,
  the state is cleared. Values the game set since that load began are kept. A New Game is meant to be caught the same
  way. A save loaded with the in-game menu's Data > Load brings its state file, or starts empty without one. Another
  save is only reached through the title screen or that Load, so a save time that moves in the world with neither since
  belongs to the same play (a fast travel re-stamps it): the state follows the new time and keeps its values.
- **Leaving a mod's land.** The file records the region the player saved in and the last spot outside every mod's
  `regions`, sampled twice a second while playing. A spot counts once the next sample is outside too, and none counts in
  the 10 seconds after a jump or a load (the position changes seconds before the region does). Interiors that are worlds
  of their own, and land past the game's own (about 10.5 km from the middle of the map), never count. A save made on a
  mod's land may load where that land isn't there:
  - On the game's own map (an island in its sea): when the mod the region belongs to is off, the party goes to that
    spot.
  - Past the game's own land: when the map as it is now has no first area or no navmesh tile there
    ([map-mods.md](map-mods.md), "Land far from the middle"), whichever mod was switched off, removed or left out, and
    whether the land had a region or not. The loading screen would never end there. With the ground still there the
    party stays, its region's mod on or off.

  The whole party is moved before the world loads, with its Skells. A player who flew out there and saved in the Skell
  starts where they got in. A save with no such spot (made without a state file, or by an older build that took the far
  land itself for the spot) starts at a landing in Primordia. The log says where the party went, and a
  line at the top left says why. The save file is not written: with the mod back on and the game restarted, the save
  loads where it was made, until the player saves over it.
- **FrontierNav sites.** The game saves a site's state (found, the data probe on it) in its own save data by site
  number. A mod's site keeps its number as long as the records file does ([mod-ids.md](mod-ids.md)); with that file
  lost, on another computer, or after its number went to another mod while it was off, it has another one. So the file
  records every mod site by mod id and name, with its number and its state in that save:

  ```json
  "sites": { "mods": { "ashen-shoal": { "relay": [110, 1, 0, 0] } }, "save_time": 1797025283 }
  ```

  When the save loads, each recorded site's state goes to the number the site has now, before the world loads. A number
  whose recorded site is elsewhere now, or off, goes back to not found, so a site never gets another site's probe. The
  records of a mod that is off stay in the file, and its probes come back with it; the save's own data has them as not
  found meanwhile, which is what a build without these records reads. A save without records is left as it is. An
  older build copies the records unchanged into the saves it writes; the save time inside them no longer fits then, and
  they are not used, as they may be older than the save. The game reads its site table once, at start-up: a mod
  switched while the game runs brings or takes its sites at the next start, and until then the sites of this start stay
  in play and are recorded.

## Saves that need a mod

A mod can say that a save made with it must not be played without it. Its `mod.json` names which saves:

```json
"saves_need": { "which": "marked", "flag": "own-camp", "text": "The camps in this save only work with the mod on." }
```

- **`which`** (required): `every`, each save written while the mod runs; `new`, the saves of a New Game started while the
  mod runs; `marked`, a save written while the flag named by **`flag`** is set. `none` says that no save needs the mod: nothing below
  happens, and the mod catalog shows its **Save safe** badge ([mod-catalog-cards.md](mod-catalog-cards.md#saves-that-need-your-mod)).
- **`flag`**: one of the mod's own `flags`, for `marked` only. The mod sets it from its tables or its code. A flag with an
  `answer` can't mark a save, as no save keeps it.
- **`text`** (optional): why, in a sentence or two, at most 399 bytes. A longer one is left out, with a log line.

A `saves_need` that breaks these rules is left out with a log line, and the rest of the `mod.json` counts. Without one, a
mod's saves need nothing. Before a save loads whose mod isn't running, the game asks ("The question before a load" below).

The slot's state file lists the mods, and a save that needs none has no such part:

```json
"needs": {
  "mods": { "quiet-camps": { "name": "Quiet Camps", "version": "1.0.0" } },
  "save_time": 1797025283,
  "slot_file": "696832-0123456789abcdef"
}
```

- The list is worked out as a save is written: what the save needed already, plus each running mod whose `which`
  applies. It only grows. A save that is only loaded stays as it is.
- The mod's id decides. `name` (the `mod.json`'s `name`, or the id) and `version` are for messages, also once the mod is
  deleted; they are those of the last save written while the mod ran.
- The list stays while a mod is off, and when a mod's saved data is forgotten (`mod_state_forget`). Another save or a New
  Game replaces it with its own.
- **Another file in the slot.** `slot_file` is the size and the FNV-1a 64 of the slot's data file. When the list's save
  time is the state file's own but the data file is another, something else replaced the slot, and the list doesn't count.
  When the save time is another one, an older build wrote the file: it copies the list along as a part it doesn't know,
  and the list counts. Once this version writes a save that needs nothing over that slot, the list no longer counts: the
  old state file is deleted when the new save has nothing of any mod, and gets no successor.
- **A New Game** is told by the save time: 0 in the world for the first 40 seconds or so, and never for a loaded save. A
  time of 0 at the title screen doesn't count. The New Game's mods are noted once the state of the save before is
  emptied, about two seconds into it, and they stay when the game stamps the first real time.
- **A mod runs** when it is on, was on when the game started, and wasn't left out by the loader (a capability, the game's
  version, all or nothing). One turned on later runs from the next start, unless it is a mod that switches in play, which
  runs as soon as it is on. A mod whose `mod.json` names a Lua `script`
  needs that script to run too. A Lua mod with a `mod.ini` runs until the game closes; its `mod.json` may use `every` and
  `new`, but not `marked`, since the flags of such a mod are not kept.
- **At the start.** The game looks at its saves about two seconds after it starts. The list of mods the game started with
  stays open until the title's first file, so a mod whose capability the boot registers late still counts. Until the Lua
  host has listed its mods, a mod with a script counts as running while it is on, so no save is said to miss it then.
- A feature built into the recomp has no mod folder, so nothing here answers for it.

`mod_state.h` has the calls: `mod_state_slot_needs` (a slot's list, without loading the save), `mod_state_mod_running` and
`mod_state_needed` (the save in play).

### The question before a load

A save whose mod isn't running stays where it is, in Continue and in Load Game. The rows of the Save and Load screens name
the mod ("Needs Quiet Camps", [save-slots.md](save-slots.md)), and picking the save asks first (game version 2.0.0):

- **Turn it on and restart** turns on every mod the save needs, and what those need, and names what else goes on or off. A
  mod starts with the game, so the game restarts, and the player picks the save again. A mod that is on and only waits for
  the next start needs the restart alone. The choice is missing when a restart can't help: a mod isn't installed, is on and
  still doesn't run, or two of them conflict. The box then says which.
- **Load anyway** loads the save as it is. Nothing is remembered: the next load asks again.
- **Cancel** (B, Esc, or closing the menu) goes back to the same row.

From the main menu's Load, in the world, the box also says that what was played since the last save is lost, as with any
load and with the restart.

How it works (`runtime/saves_need.c`, the hooks in `recomp/saves_ask.py`, the box in `runtime/ui/saves_ask.cpp`):

- The hooks sit where the game reads the confirm button: in the title's row of choices (`main+0x9070ac`, and the choice at
  `main+0x9070c0`) and in the Load screen (`main+0x666294`). A fourth (`main+0x907034`) keeps the title's cursor where it is until
  the answer: the game reads it again after the press, and one on New Game would start a new game. A pick whose save needs a missing mod is held back, and the
  screen gets no presses until the answer, nor any other press of that frame (B with A would close the Load screen under the
  question). A pick whose screen is gone all the same is dropped when a Save or Load screen opens. "Load anyway" gives the same press to the game again, so the game does all the
  loading, and its own "Load this save?" question comes as always.
- **Continue's save** is the one the title has read: the save time in the game data, looked up in the state files of all
  slots, as the Load screen may have shown another page since.
- The box is ours, in the F1 menu, because the game's own message box takes none of our choices. If the menu can't draw,
  the save loads as picked.
- A slot's files are looked at only after a save or a change of the save's folder, and read only when they changed. Whether
  a mod runs is asked each time. No save file is changed by any of this.

The mod's page and the confirms ([mod-catalog-cards.md](mod-catalog-cards.md), "Saves that need your mod") say the rest: the
mod's sentence before it goes on, also when another mod, a profile or a collection turns it
on; how many saves need it before it goes off, the save in play included, and then the cursor starts on **Cancel**. "Forget this save's data" is greyed on a save that needs the mod.

## Features of the runtime that mods switch on

The same file can hold state for the runtime's own features, so a feature built into the recomp can ship as a mod
that a player turns off like any other:

- **Features.** A mod's `mod.json` may name features, for example `"features": ["example.extra-rules"]` (ids follow
  the mod id rule, up to 8). A feature is on while an enabled mod names it. If several do, the one highest in the
  priority list owns it (`mod_state_feature` in `runtime/mod_state.h`). The mod needs no game files. To tune the
  feature, it can change the game tables the feature reads, which the bdat merge combines like any other change
  ([bdat-merge.md](bdat-merge.md)). The runtime's are `enemy-index-stages`
  ([enemy-index-stages.md](enemy-index-stages.md)), `creator-hairstyles` ([character-creator.md](character-creator.md))
  and `creator-facial-hair` ([character-creator-beards.md](character-creator-beards.md)).
- **Options and answered flags.** A mod can give the features it names numbers in `mod.json` (`"options"`), and the
  feature can answer the mod's flags and hear them being set, so the mod's tables and scripts talk with it through the
  game's own flag calls ([mod-flag-answers.md](mod-flag-answers.md)).
- **Values.** Runtime code keeps per-save numbers of its own in a `values` object inside a section
  (`mod_state_value`, `mod_state_set_value`), in one of two places:
  - Under the id of the mod that turns the feature on. While that mod is off, the values stay dormant like its flags,
    and they come back when it is on again.
  - Under a runtime owner the code registers (`mod_state_owner`), whose section is always read.

  A [WebAssembly mod's](wasm-mods.md) own numbers are there too, as `store/<key>` (`runtime/mod_store.c`).
  A section without values is written exactly as before. A build without the feature keeps the section as it was.
- **Loads.** `mod_state_loads()` changes each time the state is replaced: a slot loaded, another save or a New Game,
  or mods switched. `mod_state_current()` is 1 only while the state belongs to the save the game holds.
  `mod_state_same_play()` is also 1 while the game has moved its own save time, as a fast travel does, and the state is
  about to follow, but not for a time that moved at the title or while the in-game Load screen is up. So a feature reads
  its values again after each load, and it writes nothing while a load is under way.

## Mods that need a capability

Some game-file mods (those listed in `romfs-enabled.txt`) only make sense on a build that has something a given build
may lack, or has switched off. Such a mod says so in its `mod.json`:

```json
{ "id": "ice-shelf", "version": "1", "requires": ["globe"] }
```

- **Capabilities** are names the runtime's own code registers, on or off (`mod_capability_set` in
  `runtime/mod_state.h`); a name follows the mod id rule, and a build has at most 32. Which ones a build has, and when
  each is on, is up to the code that registers it, at boot before the game opens its first file (`runtime/boot.c` is
  the place). The mod loader keeps no list of its own. This build registers these, always on: `row-keys`
  ([mod-ids.md](mod-ids.md), "Row keys"), `row-like` ([bdat-merge.md](bdat-merge.md), "Tables of only some rows"),
  `row-remove` (the same, "Removed rows"), `flag-answers` ([mod-flag-answers.md](mod-flag-answers.md)),
  `settings-pages`, `setting-flags` and `setting-variants` ([mod-settings.md](mod-settings.md)), `patch-names`
  ([file-patches.md](file-patches.md), "Numbers of the mod's own flags"), and `wasm-mods` and `wasm-draw` ([wasm-mods.md](wasm-mods.md));
  and `mod-tutorials` ([tutorials.md](tutorials.md#from-any-mod)), `game-events`, `chest-events`, `mod-rules`, `answer-chest-bonus`
  and `ask-chest-bonus` ([mod-logic.md](mod-logic.md)), `mod-screens` ([mod-screens.md](mod-screens.md)),
  `creator-hairstyles` ([character-creator.md](character-creator.md)) and `creator-facial-hair`
  ([character-creator-beards.md](character-creator-beards.md)), on for the 2.0.0 game only. Capabilities are not other mods:
  `requires` here names no mod (unlike `requires=` in a Lua mod's `mod.ini`, which lists the mods it needs), and a mod
  id written there is a capability no build has, so the mod is never loaded.
- **A mod whose requirement is unknown to this build, or off, is left out as if it were turned off.** Each time
  `runtime/romfs_mods.c` builds its map of the mods' files (a change of the enabled mods, a mod updated in place, or a
  capability switched), it asks each enabled mod once (`mod_requires_unmet`) and keeps the answer; everything else
  that reads the enabled mods takes that answer (`romfs_mods_unmet`). A left-out mod's files aren't
  served, its tables aren't merged, its map pieces and minimap tiles aren't built, its numbers aren't handed out, and
  its section of the mod state stays dormant like any turned-off mod's. It stays in `romfs-enabled.txt` in its place,
  so the player's order is kept. Its cheats follow their own list (`cheats-enabled.txt`), as a turned-off mod's do.
- **The log** says so at each change of the enabled mods (`romfs mods: ice-shelf left out: needs globe (unknown to
  this build, or off)`). A start's first look can come before the build's capabilities are registered; the line then
  says that the mod waits, and the next look, once they are registered, says whether it is left out. **The Load order
  tab** of the Mod Catalog shows it on but not loaded, with what it needs: "On, not loaded: needs globe". **The mod's
  page** says the same for a capability that is switched off, and "On, not loaded. It needs a newer XCX Recomp." for one
  this build doesn't have.
- **Switching a capability applies at the next look at the list** (the next file the game opens, or the F1 menu's
  next look). The mods are read again, so a mod that needs it comes in or goes out
  as if the player had switched it, and its saved state comes back with it. As for any mod switched while the game
  runs, its data tables and map pieces follow at the next start (the Load order tab says so).
- A `requires` that is there but not a list of names (a single string, a number in the list, a name outside the mod
  id rule; a name is compared as written, so one with an escape in it is outside the rule) leaves the mod out as well,
  and the mod's page and the log say that its list is not a list of names: a mistake there never loads the mod where it
  doesn't belong. So does a `mod.json` that is not JSON before its `requires` but names one anywhere. A `mod.json` that
  is not JSON and names no `requires` counts as having none; the mod state reports the file. A UTF-8 byte order mark
  at the start is skipped.
- A `requires` edited by hand while the game runs counts from the next change of the enabled mods.
- Cost: each change of the enabled mods reads each enabled mod's `mod.json` once more. The other readers and the F1
  menu ask the kept answers (a mod listed since the last change is asked directly until the next one). Nothing per
  frame or per file the game opens.
- **XCX Setup's Mods tab** says the same. Setup can't know what a build has, so the game writes what it
  registered to `mods/capabilities.txt` at boot, after the boot's own registrations (`mod_capabilities_publish`,
  called from `runtime/boot.c`), and again at each later registration or switch. Lines starting with `#` are
  comments; each other line names a capability, then `on` or `off` (a reader ignores any words after those). A build
  that registers none writes the comments alone. With that file, the window's Mods tab says for such a mod "On,
  not loaded: needs globe" (or the same words about a `requires` that is not a list of names), and an Off mod reads
  "Off. Needs: globe" while the build lacks it. Without it, or with one older than the game's exe (the game never
  ran, or ran before there was a `mods` folder, a build from before the file, or an update not yet started: the game
  rewrites it at each start), the window says what the mod requires: "On. Needs: globe". It reads each `mod.json`
  the way the game does (`installer/mods.py`, `requires_unmet`, a port of `mod_requires_unmet` that
  `tests/mod_state_test.py` holds to the game's answers), and it reads them at each listing, so a `requires` edited
  while the game runs shows there before the game takes it (at its next change of the enabled mods).
- Limits: a build without this check ignores `requires` and loads the mod, so the key keeps a mod out only of the
  builds that know it.

## Collectibles

A mod can add collectibles: new rows of `ITM_CollectList` past the game's 300, with their text and their
`collepediareward` rows. Each one is named in `mod.json` as a row:

```json
"rows": [ { "table": "ITM_CollectList", "name": "ember-melon" },
          { "table": "collepediareward", "name": "ember-veg-line" } ]
```

- **Registered and reward marks.** The game marks a collectible registered with flag 8555 + its row, and a reward
  paid with flag 8855 + its reward row. The two ranges touch, so a mod's collectible row 301 would be the game's
  reward row 1's mark, and a reward row past 115 a game flag outside both. For a mod's rows these marks are kept in
  the mod state instead, among the mod's flags as `collect/<name>` and `collect-reward/<name>`. The game's own rows
  keep their flags.
- **The game's own rewards.** Two of the Collectopedia's checks walk every row of a table: every row of a category
  registered (the reward for a category on every continent) and every reward paid (it unlocks an achievement). There
  a mod's row counts as done, so it never holds back those game-wide rewards. A mod's row placed on one of the game's
  continents is part of that continent's page, so it counts toward that page's own line and region rewards like the
  game's rows there.
- **The item box.** The game holds collectibles in a list of 300 entries in its save, one per kind held, and its own
  300 kinds fill it. While an enabled mod names collectible rows, the list gets room for them as well: the game's
  entries still go to the save as before, and a mod's collectibles held go to the mod state as values of that mod
  (`held/<name>` = the count, `held-b/<name>` and `held-c/<name>` = the rest of the entry). They come back with the
  save and stay dormant while the mod is off.
- **Pictures.** A named collectible's picture in the Collectopedia and the item info window comes from the mod's
  `collectopedia/items/<name>.dds` ([collectopedia-pictures.md](collectopedia-pictures.md)).
- A row the `mod.json` doesn't name, or whose name is too long for its marks' names (over 87 bytes, 80 for a reward
  row), keeps its marks under `_undeclared`, by number (`collect/302`). In the item box it stays in the save's own
  list, as the game keeps it there without this (one of its 300 entries).
- `collect/` and `collect-reward/` begin the marks' names, so a mod's flag or reward whose name begins with them is
  not kept by its name: its values are kept by number under `_undeclared`, with a line in the log.

`discovered/<region name>` is a mod region's own discovery flag, for a region whose row names none
([regions.md](regions.md), "Discovery flag"). A flag the mod declares by that name is the same flag; a reward whose name
begins with `discovered/` is kept by number, with a line in the log.

## Setting

`mod_state` in `xcx.ini` (`[files]`), or `XCX_MOD_STATE`: `1` (default) on, `0` off (any other value is on). Off,
mods' flag ids reach the game's own flag storage as they would without this feature, the Collectopedia's flag ids stay
as the game forms them, no state file is written, and the party is never moved off land that isn't there. Read at the
first frame.

## How it works

The code generator (`recomp/mod_state.py`) adds these hooks to the 2.0.0 build's main module, each site checked
against the instruction it expects when the code is generated:

- the entry of the game's flag test (main+0xc96d0) and flag set (main+0xc94a0): for a mod flag id the value comes
  from or goes to the mod state, and the game's function doesn't run;
- the survey reward grant's entry (main+0x561b90), its claimed-mark test (main+0x561cd0) and its claim
  (main+0x561f78): for a mod row the mark comes from the mod state and the claim leaves the game's 320-bit block as
  it was;
- after each of the 17 adds in the game that form a Collectopedia flag id (8555 + a collectible row, 8855 + a reward
  row: the Collectopedia menu, a collectible picked by category, a count for another screen): a mod row's id becomes
  an id past 0xFFFF (0x10000 + row, 0x20000 + reward row) that only the flag hooks above answer (`mod_collect_flag`,
  `mod_collect_reward_flag`), and at the two checks over all rows one that reads as set.

An instruction patch (a code cheat's, for example) at the mark test, the claim or one of the 17 adds would drop the hook
there, so the generator refuses it. It refuses one at the claim's store (main+0x561f7c) too, as the claim's hook works
for that store.

`runtime/collect_box.c` points the inventory's collectible list (its record of begin, end and capacity) at a longer
array of its own while a mod names collectibles. Every frame it writes the entries of rows no mod names back into the
save's block, each in its own slot and only where one changed, and the named rows' entries into the mod state. A load
or a New Game, which put the list back on the block, makes the array again; a named row that the save's own list
holds (from play while the mod was off, or before it named the row) moves to the mod state then, added to what that
holds, and leaves the list in the same step. The mods' rows take the slots past the game's 300, so the game's entries
keep theirs. Between a load replacing the mod state and the game putting its list back, nothing is written.

The runtime side is `runtime/mod_state.c`. `runtime/fs_host.c` tells it which slot files the game wrote and which one
it read to the end (a load), and calls it right before each Commit. `runtime/romfs_mods.c` lists the enabled mods and
tells from the files the game loads whether it is at the title screen or in the world (the game data stays in place
at the title, so this is how a load is told from the save screen listing the slots). `runtime/load_menu.c` tells it
when the in-game menu's Data > Load loads a save. `runtime/boot.c` calls it once a frame.

## Cost

- A flag test or set of the game's own flags: one comparison and one bit test (flags the runtime hooks,
  [mod-flag-answers.md](mod-flag-answers.md)). A mod flag: a lock and a search of the enabled mods'
  declarations (a few microseconds with a few hundred of them), and a look-up of the stored value by its hash, whatever their number.
- Collectibles, while a mod names some: once a frame a lock, a pass over the box's list (up to 300 + the mods' entries
  of 12 bytes) and two compares of the save's 3.6 KB block; a value is written to the mod state only when a mod's
  entry changes. At a load: one pass over the mod state's values for the mods' entries. With no mod naming
  collectibles: the lock and a pointer compare a frame.
- Once a frame: a lock and a few reads of game memory. Twice a second, while a mod with a `mod.json` is on: the party
  leader's position is sampled. The enabled mods' `mod.json` files are read when the enabled mods change, under the
  lock the mod flag calls wait on (a few milliseconds at most for small files).
- Each of the 17 Collectopedia adds: a call and one comparison for a game row; for a mod row, the mod flag cost above.
  A change of a mod row's mark is logged, one line.
- Each save with mods: one small JSON file per slot written, without a flush of its own (the Commit flushes the save).
- Each save that needs a mod: each slot's data file (about 700 KB) is read once more for its checksum. Measured on a busy
  PC: 4 to 5 ms, nearly all of it the read. Other saves read nothing.
- While a save loads: eight positions of the game data are compared with the edge of the game's own land each frame;
  only one past it has the map's headers looked at, once.
- With no game-file mod that has a `mod.json`, and no mod flag ever set, nothing is written, and nothing logged unless a
  save from land that isn't there is loaded.

## Limits

- Setting a mod flag sends no change notification. The game's flag set notifies only for a few ranges of low ids
  (the highest is 4097), so it would notify nothing for a mod flag's id either; a mod's script that needs a flag reads
  it with the flag test.
- Only the 2.0.0 update's build gets the hooks (as with the game-file mod loader); on other builds mod flags reach the
  game's storage.
- Changing a mod's tables needs a restart, as for any data the game reads at start-up; `mod.json` is read again when
  the enabled mods change.
- Marks that a build without these hooks already wrote for a mod's rows went into the game's flags (a collectible
  row 301 into the paid mark of the game's reward row 1); they stay there and are not moved to the mod state. A value
  that such a build kept for a mod's flag or reward named `collect/<row>` or `collect-reward/<row>` is read as that
  row's mark.
- Collectibles: at most 2048 kinds of mods' collectibles in the box, and a row number above 8191 doesn't fit an entry;
  both are said in the log. A save the game writes in the same frame an item changes holds the box as it was the
  frame before. Mods switched on or off while the game runs change the box at the next load (or at once, if no mod
  had collectibles before); a mod switched off keeps its values as they were, and one switched back on gets the box's.
  A mod's collectibles held live in the mod state, so a build without this, or the save loaded with the mod off,
  shows none of them (they come back when the mod is on again on a build with it). Bits 29-31 of an entry's first
  word are not kept for a mod's collectibles.
- A load whose game data takes more than a minute to hold the save's time is not given its file (counted from the slot's
  read for the menu's Load, from the end of the title screen for a save picked there).
- The spot outside mod land is the last one sampled; a save made on a mod's land in a session that never left it uses
  the spot from the file it loaded.
  An older build could take a mod's island for that spot after a fast travel onto it; such a save still loads in the
  sea where the island was. A spot sampled in a flying Skell is in the air. A player
  who got into a Skell on a mod's island, flew past the game's own land and saved there starts where they got in, so in
  the sea when both lands are gone.
