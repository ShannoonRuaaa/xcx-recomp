# Our own mods as folders

A feature whose code is part of XCX Recomp can be a mod with a folder in `mods/`, as any other mod is. Its code is in `xcx.exe`, or,
as for [Kill Chain](kill-chain.md), in the folder too, as rules and a script; everything else of the feature is in its folder: what it is called, its page and pictures, its settings, its texts, its
tutorial, its artwork. On or off is in `mods/romfs-enabled.txt` and the choices are in `mod-settings/<id>.ini`, as for any
mod. Nothing of a mod is in `xcx.ini`.

Some of these features were settings in `xcx.ini` before. The first start with the folder takes the old choice over once
(`runtime/mod_carry_rows.c`).

A folder with a `mod.json` that names no script, and no `mod.ini`, is a game-file mod whether it has a `romfs/` or not: for the
Mods tab of XCX Setup (`installer/mods.py`, `kind_of`) and for the game (`runtime/mod_library.c`, `scan_entry`).

This page is the format. `tools/check_mod_folders.py` checks a folder against it.

> **Status.** The mod's page in the [Mod Catalog](mod-catalog.md) shows the card, its pictures, the README, the changelog, `credits`
> and, for a mod of ours, the tutorial. Battle Spoils reads its texts and artwork from its folder, [Feats](feats.md) its texts and tutorial. A mod's
> [page in the game's menu](mod-screens.md) uses the folder's texts, and its [tutorial](tutorials.md#from-any-mod) in play its texts
> and pictures. The comments in a README, such as `<!-- side -->`, are marks for [the page's layout](mod-page.md), and a Markdown
> viewer skips them.

## The folder

| Path | Holds |
|---|---|
| `mod.json` | id, `version`, `"all_or_nothing": true` ([mod-all-or-nothing.md](mod-all-or-nothing.md): about the game's files, not our code), `scope`, `coop`, `applies`, `features`, `requires`, `logic` ([mod-logic.md](mod-logic.md)), `draw`, `card`, `credits`, `settings`, `tutorial` ([mod-state.md](mod-state.md), [mod-catalog-cards.md](mod-catalog-cards.md), [mod-settings.md](mod-settings.md)) |
| `library.ini` | name, descriptions, `builtin = 1`, `default` ([builtin-mods.md](builtin-mods.md)) |
| `README.md`, `README.<lang>.md` | the page's Overview: what the mod is and does, for the player ([mod-page.md](mod-page.md)) |
| `CHANGELOG.md`, `CHANGELOG.<lang>.md` | the page's Versions tab: `## 1.0.0`, an empty line, `- Initial release`; the newest version on top |
| `pictures/` | the cover, the gallery and the pictures the README names |
| `text/<lang>.json` | the words the feature shows while you play |
| `text/words.json` | the game's own words those texts use |
| `tutorial/` | the tutorial's pictures |
| `art/` | PNG pieces of the feature's own artwork |
| `main.wasm`, `main.c` | the script of a mod that `mod.json` names it in (`"draw"` or `"script"`, [wasm-mods.md](wasm-mods.md)), always with its source. `tools/wasm_mod/make_ours.py` makes the one of the other |
| `romfs/` | data tables and patches, only for a mod that has some |

The source of a folder is `tools/data/builtin-mods/<id>/`, laid out the same with one difference: `romfs/` is called
`files/` there, since a folder named `romfs` is kept for game files. Nothing in it is generated but a script's `main.wasm`. A source folder with a
`README.md` is installed by XCX Setup (`installer/mod_folders.py`); one without is still built into `xcx.exe`
([builtin-mods.md](builtin-mods.md)).

The files of a released version never change: any change to a folder, a corrected word included, raises `version` in
`mod.json` and `library.ini` and adds that version to the changelog.

The name in other languages is `"name"` beside `"tagline"` in the card's `"text"`.

A card of ours may have `"perf_deck"`: one line with the frame cost we measured on a Steam Deck, also in the card's `"text"` for the
other languages; the page puts "Steam Deck:" before it. `"perf"` is the same without a system before it, so it has to name the one it
was measured on. The catalog shows both for our own mods only; in any other mod's card they are ignored.

`features` names the feature by the mod's id: `"features": ["target-lines"]` in the mod `target-lines`. That is what switches the
code on (`mod_switch.h`).

## Texts

`text/en.json`:

```json
{
  "format": 1,
  "texts": {
    "counter": "Hits x%d",
    "tutorial.title": "My Feature",
    "tutorial.end": "These end it: {TRAVEL}, coming into {NLA}."
  }
}
```

- A name is lowercase letters, digits, `.`, `_` and `-`, at most 63. A name is never reused for another meaning.
- `<lang>` is one of `en ja fr de it es ko zh-Hans zh-Hant`. A text needs the languages of the place it shows in: the menu
  and our overlays have `en` and `zh-Hans`; the game's own screens and the tutorial have all of them. A file holds only
  the texts its language needs.
- `%d`, `%s` and the like are filled in by the code; a translation has the same ones in the same order. In such a text a percent
  sign is `%%`. In a text the code doesn't fill in, and in a tutorial, it is `%`.
- `{NAME}` is a word of the game's own, read from the player's copy of the game in their language, so none of the game's text is
  in the folder. The name is capitals, digits and `_`. `words.json` says where the word is and what to show when it can't be
  read. `{BTN_A}`, `{BTN_Y}`, `{BTN_PLUS}` and `{BTN_MINUS}` are the icon of what the player has on that button.

`text/words.json`:

```json
{"format": 1, "words": {"TRAVEL": {"table": "A72ADBD0", "row": 254, "en": "Fast Travel"}}}
```

A feature lists the texts it uses in its code (`folder_text.h`) and asks by number, so a look costs an array index.

## Tutorial

In `mod.json`:

```json
"tutorial": {
  "id": "my_feature",
  "tab": "combat",
  "title": "tutorial.title",
  "pages": [{"picture": "tutorial/1.jpg", "text": "tutorial.1"}, {"picture": "tutorial/2.jpg", "text": "tutorial.end"}]
}
```

- `title` and `text` are names in `text/`. A page has at most three lines, broken with `\n` (the game's window doesn't wrap),
  and at most 511 bytes.
- `tab` is `combat`, `field`, `menu` or `system`. 1 to 8 pages. A picture is a baseline JPEG of 704 x 400.
- `id` is what a save keeps to know the tutorial was shown. It never changes. For a mod without `features`, ours or anyone's, it is ignored: the mod's id counts.
- When the tutorial opens in play is the feature's code, and in a mod without `features` its rules, its script or `"opens": "start"`
  ([tutorials.md](tutorials.md#from-any-mod)).
- **Show me how** on the page of a mod of ours in the Mod Catalog shows the same pages in a window of its own, in the menu's language,
  with the mod on or off and no save loaded. It draws the button icons and leaves out the game's other text tags, wraps a line that is
  too long, and shows no picture over 500 KB.

## When the folder and the code are from different versions

The mod keeps working. Each thing that doesn't match falls back alone:

| What doesn't match | What happens |
|---|---|
| A text is missing in the player's language, or its `%` parts differ there from what the code fills in | English |
| The same in English | the text's name, and a log line |
| A text the code doesn't use | ignored |
| A setting the folder doesn't have | the code's default |
| A setting the code doesn't know | shown, without effect |
| A tutorial picture is missing or can't be used | the game's "no image" frame |
| A tutorial page's text is missing | the page is left out |
| A piece of artwork is missing | that piece isn't drawn |
| The folder is missing | the feature is off; running XCX Setup again puts the folder back |

A mod is stopped only when it asks for that, with `"requires": ["<id>-<number>"]` ([mod-state.md](mod-state.md), "Mods that need a
capability"): for data tables or patches that would harm a save, crash, or change the game wrongly with other code. The code
registers every number it still works with, so an older folder goes on working. A folder without data asks only when it
has rules or a script: for the capabilities they use.
