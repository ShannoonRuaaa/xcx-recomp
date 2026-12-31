# Built-in mods

The Mod Catalog calls these mods **Included**. The code, the folders and this page call them built in.

Some mods come with XCX Recomp itself: optional changes, most of which need code in the port as well as data, so they
ship with the build that has that code. Kill Chain has none there: it is made of what any mod can use. They are game-file
mods like any other: each has a card in the mod catalog and a row in XCX Setup's Mods tab, with its own switch and
description. They are Battle Spoils, Bigger Item Stacks, the Classic Enemy Index, Facial Hair Styles (whose files the game
makes on the player's PC: [mod-builds.md](mod-builds.md)), Feats, Kill Chain, More Hairstyles, Party AI Positioning and
Target Lines. Two things set them apart:

- **They can be turned off, not removed.** Remove is grayed, since a built-in mod can't be downloaded again. Turned
  off, it changes nothing in the game. A mod is built in when its id is on the build's list and its `library.ini` says
  `builtin = 1`: a copy of its folder under another id is an ordinary mod, and so is somebody else's mod under that id.
- **XCX Setup installs their folders** ([mod-folders.md](mod-folders.md)), and puts back a missing or changed file each
  time it runs. The game never writes them. When a folder is gone, that mod is off and the mod catalog says to run XCX
  Setup. To change a built-in mod, copy its folder under another id, drop `builtin`, `default`, `group`, `group_name`
  and `part` from the copy's `library.ini`, and change the copy.

On or off is the player's choice in `mods/romfs-enabled.txt`; neither an update nor going back a version changes it.

## Coming from an earlier build

Earlier builds carried the Classic mods inside `xcx.exe`, wrote their files at every start and listed them in
`mods/builtin-mods.txt`. This build leaves those folders alone and takes their ids off that list; XCX Setup then
replaces the folders with the released ones. An earlier build started afterwards writes its own files into them again
and keeps the player's choice, because a folder that is already there is never a first install.

The game still deletes the folder of a mod on that list that isn't ours any more, as long as its `library.ini` says
`builtin = 1`. `builtin_mods = 0` under `[files]` in `xcx.ini` (or `XCX_BUILTIN_MODS=0` in the environment) turns that
off too. Links are never followed.

## Making one

A built-in mod lives in `tools/data/builtin-mods/<id>/`. The whole layout is in [mod-folders.md](mod-folders.md), and
`tools/check_mod_folders.py` checks it. Its id also goes on the list in `runtime/builtin_mods.c` (`OUR_MODS`). The parts
every game-file mod has:

| File | Installed as | Holds |
|---|---|---|
| `mod.json` | `mods/<id>/mod.json` | as for any game-file mod ([mod-state.md](mod-state.md)): its `features`, flags, rows, and `"all_or_nothing": true` ([mod-all-or-nothing.md](mod-all-or-nothing.md)), and its mod catalog `card` ([mod-catalog-cards.md](mod-catalog-cards.md)) |
| `library.ini` | `mods/<id>/library.ini` | name, descriptions, `builtin = 1`, `default = on` or `off`, a group (below) |
| `files/...` | `mods/<id>/romfs/...` | tables of only some rows ([bdat-merge.md](bdat-merge.md)), file patches ([file-patches.md](file-patches.md)) |

The card needs an `author` and a `tagline`: with the name they are what the What's new window says about the mod in the
release that brings it, and `python tools/gather_changelog.py --check` refuses a mod without them or with one too long.

Only our own data goes in: rows we write and file patches. Never a copy of a game file. The id follows the mod id
rule (a lowercase letter, then letters, digits and `. _ -`, at most 64, no dot at the end, and no name Windows keeps for a device, such as `aux` or `con.x`); file names use letters,
digits, `. _ - /` and spaces.

Every built-in mod is all or nothing: a part that half applies after a game update is worse than one that says it
didn't apply ([mod-all-or-nothing.md](mod-all-or-nothing.md)). `tests/builtin_mods_test.py` checks the key is there.
Before a release, `xcx.exe --check-mods` on each supported game version shows every built-in still fits.

`library.ini`, as the Classic Enemy Index has it:

```ini
name = Classic: Enemy Index
description = One or two sentences: what it changes, and that off is the game as it ships.
description.zh-Hans = The same in Simplified Chinese.
author = TechnoOerba
version = 1.0.0
kind = romfs
builtin = 1
default = off
group = classic
group_name = Classic
part = enemy-index
```

- **Descriptions** in English and Simplified Chinese are required for a built-in mod (the test checks), and must
  fit their fields: under 400 bytes in English, under 800 in Simplified Chinese (UTF-8); a longer one is not shown at
  all. On a card without a `tagline` the catalog shows the first line of the Chinese one when the menu is in Simplified
  Chinese and of the English one otherwise; XCX Setup shows the English one. Any mod may carry them. A mod that is also
  in the library shows the library's text in English; in Simplified Chinese its own text comes first, since the library
  has none.
- **Group**: built-in mods that belong together share a group. In XCX Setup they show as one entry ("1 of 3 parts
  on") that opens on its parts, as a library entry with parts does ([installer.md](installer.md)). A part's `name`
  starts with the group's name and ": ", which the list leaves out under the entry. In
  the mod catalog each of them has its own card.
