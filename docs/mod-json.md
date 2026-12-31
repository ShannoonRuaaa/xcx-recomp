# mod.json, field by field

Every file a mod can describe itself with, and every key in them: what it takes, what happens without it, and what happens
when it's wrong. This page is for looking things up. [`xcx.exe --check-mod`](mods/06-test-your-mod.md#check-the-files) finds the mistakes in
a mod's files.

| File | For |
|---|---|
| [`mod.json`](#modjson) | any mod |
| [`mod.ini`](#modini) | a Lua mod, instead of `mod.json` |
| [`library.ini`](#libraryini) | the version the Mod Catalog shows for a mod, and its name and author where `mod.json` has none; written by an install |
| [`collections/<id>.json`](#collections) | a set of mods in the Mod Catalog's Collections tab |
| [Other files and folders](#other-files-and-folders) | everything beside them |

**Lengths** are in bytes of UTF-8: an English letter is one byte, a Cyrillic letter two, most Chinese characters three.

**Ids** start with `a-z` and go on with `a-z`, `0-9`, `.`, `_` and `-`. A folder's name may have 64 bytes; keep it to 63,
the most the per-save state takes. Don't end one with a dot.

**Save files as UTF-8 without a byte order mark.** The game skips one in `mod.json`, but older
versions leave out such a mod's features, flags, regions and rules. A `mod.ini` that starts with one is refused.

**Unknown keys** in `mod.json` are skipped, so a mod for a newer build still loads on an older one. A script beside one waits for a start of the game when the mod is
turned on in play ([which keys don't](lua-mods.md)). The exceptions:

- in `"logic"` and a version 2 `"settings"`, an unknown key turns off that part;
- in an entry of `"variants"`, it leaves out the whole mod;
- in `mod.ini`, it rejects the mod.

In `"variants"` and a version 2 `"settings"`, keys that start with `x-` are yours, for notes.

**Write keys and ids as they are**, not with a `\u` escape in them: most of the game's readers compare them as written.

## What makes a folder a mod

The game looks at each folder in `mods`, in this order:

1. It has a `romfs` folder: a **game-file mod**.
2. It has a `mod.ini`: a **Lua mod**.
3. It has a `mod.json` that names a `script`: a **script mod**, in Lua or WebAssembly.
4. It has a `mod.json` without a `script`: a **game-file mod** that has no files, only rules, settings, a drawing, a page or files the game makes (`build`).

A folder with both `romfs` and a `script` is listed as a game-file mod, and its switch turns both on and off.

## mod.json

At most 64 KiB when it names a `script`, else 1 MB: past that the rules and the settings page are left out.

### What it is

| Key | Takes | Without it | When it's wrong |
|---|---|---|---|
| `id` | an id, 63 bytes; pick `author.mod` for a new mod | the folder's name | none of the mod's flags, regions and other names are used. In a Lua mod it must be the folder's name. |
| `name` | text, 96 bytes. The game reads it for a mod with a `script`. The [Mod Catalog](mod-catalog.md) reads it for every mod, and a mod without one goes by the name in [`library.ini`](#libraryini), then the folder's. | the folder's name | ignored |
| `version` | text such as `"1.2.0"`, 31 bytes, without quotes, backslashes or control characters. In a mod with a `script`: `x.y.z` (23 bytes) or one whole number (9 digits). | none; `0.0.0` with a `script` | the same as a wrong `id`, also for a number instead of text; `0.0.0` with a `script` |

### For the Mod Catalog

The [Mod Catalog](mod-catalog.md) reads these keys, and [Mod catalog cards](mod-catalog-cards.md) says which of them it shows today.
The rest of the game skips them, except for `coop` in a mod with a `script`. The two right columns say how the card's reader takes them.

| Key | Takes | Without it | When it's wrong |
|---|---|---|---|
| `card` | an object, [below](#card) | a plain card | that part is left off |
| `credits` | up to 8 groups: `group`, `names` (16, 64 bytes each), `line` (160 bytes), `text` | only the author | the group is left out |
| `saves_need` | which saves can't do without the mod: `which` (`"every"`, `"new"`, `"marked"`, or `"none"` for the **Save safe** badge), `flag` for `"marked"`, `text` (399 bytes): [Saves that need your mod](mod-catalog-cards.md#saves-that-need-your-mod) | its saves need nothing, and nothing is said | the same, with a line in the log; a `text` that is too long is left out alone |
| `scope` | `"all"`, `"save"` | `"all"` | the default |
| `coop` | `"shared"`, `"local"`, `"never"` ([not for co-op](mod-catalog-cards.md#a-mod-that-isnt-for-co-op)) | unknown, counted as shared | the default; a mod with a `script` isn't started |
| `applies` | `"live"`, `"area"`, `"load"`, `"restart"` | `"live"` | the default |
| `depends` | up to 16 mods: the name of the mod's folder, or `{"id", "version"}` with that name in `id` | none | an entry without a usable `id` is left out; one whose `version` can't be used stays and counts as not met |
| `conflicts` | the same | none | an entry without a usable `id` is left out, and so is one for the mod itself; one whose `version` can't be used matches every version |

More: [Mod catalog cards](mod-catalog-cards.md).

### What it needs from the game

| Key | Takes | Without it | When it's wrong |
|---|---|---|---|
| `requires` | names of capabilities of the build, such as `"mod-rules"`; never other mods | loads on any build | the mod is left out, and so it is when the build lacks one |
| `game_versions` | up to 8 versions, such as `["2.0.0"]` | any version | the mod is left out |
| `all_or_nothing` | `true`, `false` | `false`: what fits is used | the mod is left out |

`mods/capabilities.txt` lists the capabilities your build has.

More: [All or nothing](mod-all-or-nothing.md) and [Mod state](mod-state.md), "Mods that need a capability".

### What it does

| Key | Takes | When it's wrong | More |
|---|---|---|---|
| `settings` | a settings page | the page is turned off; the mod still loads | [Settings pages](mod-settings.md) |
| `was` | old names of its settings and their options, so that players keep their choices | that entry is left out | [Settings pages](mod-settings.md), "Renaming a setting" |
| `logic` | `values`, `tables`, `texts`, `feats`, `answers` and `rules` | one mistake leaves out all of it; the rest of the mod loads | [Mod logic](mod-logic.md) |
| `tutorial` | `tab`, `title`, up to 8 `pages`, and `"opens": "start"` if it opens by itself the first time the mod is on in a save; name `"mod-tutorials"` in `requires`, so an older build leaves the mod out and says why | there is no tutorial, with a line in the log; a page with a bad picture shows none, one without a text is left out; the rest of the mod loads | [Tutorials](https://github.com/jmars125/xcx-recomp/blob/master/docs/tutorials.md#from-any-mod) |
| `script` | the script's file name: lower case letters, digits, `_` and `-`, ending in `.lua` or `.wasm`; a `.wasm` one needs `"wasm-mods"` in `requires` | the mod isn't started; with any other ending it has no script | [Lua mods](lua-mods.md), [WebAssembly mods](wasm-mods.md) |
| `draw` | the name of a `.wasm` file that draws a box on the field, made as in `script`; needs `"wasm-draw"` in `requires` | with a wrong name or without `"wasm-draw"` nothing is drawn and the rest of the mod loads; with a file that is missing, larger than 1 MiB or refused, the whole mod is left out | [WebAssembly mods](wasm-mods.md), "Drawing" |
| `menu` | a page of the mod that opens from the game's menu: `list`, `label` and `screen`, the name of its `.wasm` file; needs `"mod-screens"` in `requires` | with a wrong key or without `"mod-screens"` there is no row and the rest of the mod loads; with a file that is missing, larger than 1 MiB or refused, the whole mod is left out | [Pages of mods](mod-screens.md) |
| `api` | `1` or `2`, for a mod with a `script`; `2` without it, and always `2` for a `.wasm` one | the mod isn't started | [Lua mods](lua-mods.md) |
| `build` | the name of a builder in the game: `"facial-hair"`; needs `"mod-builds"` in `requires` | the mod isn't used | [Files the game makes for a mod](mod-builds.md) |
| `features` | up to 8 built-in features the mod turns on, each an id of 63 bytes at most | one that is no id has the same effect as a wrong `id`; those past 8 are left out | [Answered flags and options](mod-flag-answers.md) |
| `options` | numbers it gives those features, up to 32 | that option is left out | the same page |
| `positions` | `back` and `side`, each a list of art numbers (`BTL_ArtsList` rows, 1 to 2047) done from there | that number is left out | [Party AI Positioning](squad-positioning.md) |
| `variants` | up to 8 sets of files a setting picks from | the whole mod is left out | [Settings pages](mod-settings.md) |

### What it adds to the game and to saves

Each of these is a list of names the mod gives its own things. The game gives them their numbers, so two mods never clash.
All of them together hold up to 4096 names; those past it are left out.

A name has 95 bytes at most, without quotes, backslashes, control characters, or a space at either end. One that breaks
this, or an entry that isn't an object, has the same effect as a wrong `id`: none of the mod's names are used. An entry
without a name is left out alone.

| Key | For | More |
|---|---|---|
| `flags` | flags of its own: `name`, `type`, and `answer` for one that isn't stored | [Mod IDs](mod-ids.md) |
| `regions` | its own land on the map, up to 16 | [Regions](regions.md) |
| `rewards` | survey rewards | [Mod IDs](mod-ids.md) |
| `rows` | new rows in the game's tables | the same page |
| `sites` | FrontierNav sites | the same page |

### card

Everything in it is optional.

| Key | Takes | Without it |
|---|---|---|
| `author` | 64 bytes | none |
| `tagline` | one line, 160 bytes | none |
| `points` | up to 6 lines, 160 bytes each | none |
| `category` | one id or a list: `battle`, `exploration`, `story`, `characters`, `gear`, `visuals`, `audio`, `interface`, `quality-of-life`, `cheats`, `online`, `classic`, `other` | `other` |
| `tags` | up to 8 words of `a-z`, `0-9` and `-`, 32 bytes each | none |
| `library` | `true` for shared code other mods build on | `false` |
| `cover` | a picture, 1280 x 720 and 300 KB at most | a drawn pattern |
| `icon` | a picture, 256 x 256 | none |
| `gallery` | up to 8 pictures: a path, or `file`, `caption` (160 bytes) and `text`; 1920 x 1080 and 500 KB each at most | none |
| `hue` | 0 to 359, the pattern's color | picked from the id |
| `video` | an `https` address, 256 bytes | none |
| `links` | `docs`, `source`, `support`: `https` addresses, 256 bytes each | none |
| `text` | `name`, `tagline`, `points` and `saves_need` for each other language of the menu | English |

A picture's path is inside the mod's folder, in lower case, at most 128 bytes, and ends in `.png` or `.jpg`. Keep all pictures of a
mod together within 4 MB. Text that is too long is cut; anything else that is wrong is left out.

## mod.ini

A Lua mod has either this or a `mod.json` with a `script`. At most 4096 bytes, one `key=value` on a line, nothing before or
after the `=`. Any mistake rejects the mod.

| Key | Takes | Without it |
|---|---|---|
| `id` | the folder's name | rejected |
| `api` | `1` or `2` | rejected |
| `language` | `lua55-basic-v1` | rejected |
| `version` | three numbers, such as `1.0.0` | rejected |
| `name` | 1 to 96 bytes | the id |
| `coop` | `shared`, `local`, `never` (as in `mod.json`) | `shared` |
| `requires` | the folder names of up to 16 other Lua mods, with commas and no spaces | none |

`requires` means something else here than in `mod.json`: these are mods, not capabilities.

## library.ini

An install writes this file. Written by hand, it gives a mod whose `mod.json` has no name or author one in the Mod Catalog. One `key = value` on a line; a value that is
too long is ignored.

| Key | Takes |
|---|---|
| `name` | 95 bytes |
| `author` | 63 bytes |
| `version` | 31 bytes |
| `description` | 399 bytes; `description.zh-Hans` takes 799 |
| `coop` | `never`: the mod isn't for co-op ([the card](mod-catalog-cards.md#a-mod-that-isnt-for-co-op)). No other word counts here |
| `group`, `group_name` | the id (64 bytes) and name (95 bytes) of the entry this mod is a part of: the Mod Catalog shows its parts on one page |

An install ends the file with `content`, a SHA-256 over the names and contents of the mod's
other files. A folder that still matches it is replaced without a question; one that doesn't, or that has no `content`, is
asked about first and kept. Leave it out of a file written by hand.

XCX Setup and the Mod Catalog also write `kind` and `source`, and Setup writes `part` and `includes` for a mod that comes in
parts. `builtin` and `default` belong to the mods that come with the game: see [Built-in mods](https://github.com/jmars125/xcx-recomp/blob/master/docs/builtin-mods.md).

## Collections

`collections/<id>.json`, up to 4 in a mod: the first by name are read. A file that breaks a rule is left out, and the log says so.
[What a collection does](mod-catalog-cards.md#collections).

| Key | Takes | Without it |
|---|---|---|
| `format` | `1` | left out |
| `id` | an id | left out |
| `name` | text, 96 bytes | left out |
| `mods` | up to 64 whole mods (not one part of a mod in parts), written as in `depends` | left out |
| `author` | 64 bytes | none |
| `pitch` | 160 bytes | none |
| `cover`, `hue` | as on a card | a drawn pattern |
| `text` | `name` and `pitch` in other languages | English |

## Other files and folders

| Beside `mod.json` | What it is | Comes along from a zip |
|---|---|---|
| `romfs/` | the game files the mod changes or adds | yes |
| `variants/` | file sets a setting picks from | yes |
| `cheats/` | cheat files | yes |
| `minimap/`, `mapscreen/` | map tiles | yes |
| `collectopedia/` | pictures for the Collectopedia | yes |
| `text/`, `tutorial/`, `art/` | words of a mod's [page](mod-screens.md), and the words and pictures of its [tutorial](https://github.com/jmars125/xcx-recomp/blob/master/docs/tutorials.md#from-any-mod); also the words and artwork of the mods that come with XCX Recomp ([their format](https://github.com/jmars125/xcx-recomp/blob/master/docs/mod-folders.md)) | yes |
| `README.md`, `README.<language>.md` | the Overview tab of the mod's [page](https://github.com/jmars125/xcx-recomp/blob/master/docs/mod-page.md); the first 256 KiB are read | yes |
| `CHANGELOG.md`, `CHANGELOG.<language>.md` | the Versions tab | yes |
| `card/`, `pictures/` | pictures | yes |
| `collections/` | [collections](#collections) | yes |
| `main.lua`, or the files `script`, `draw` and `menu` name | the script, at most 64 KiB, or 1 MiB for a `.wasm` one | no: a zip never brings a script, and one with a script that its mod runs, beside game files, is not installed |

## Where the game keeps things

The game writes these in `mods` or beside it. They are the player's, so leave them out of what you share.

| File | Holds |
|---|---|
| `mods/romfs-enabled.txt` | game-file mods that are on, the winner first; at most 256 |
| `mods/enabled.txt` | Lua mods that are on, at most 64 |
| `mods/.previous/` | folders of mods the player had put there or changed, which an install replaced after a question |
| `mods/mod-status.txt` | mods that aren't applied, and why |
| `mods/capabilities.txt` | what this build has, for `requires` |
| `mod-settings/<folder>.ini` | the player's settings for a mod |
