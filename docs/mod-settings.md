# Settings pages for mods

A mod can give players a settings page: switches, sliders and lists, each with a description, grouped in sections, in
the menu's language. A game-file mod declares its page in its `mod.json`; a Lua mod registers the same
page from Lua (`host.settings.register`, [lua-mods.md](lua-mods.md)). Both are checked by the same rules, the values
are kept in the same file, and both show the same way: on the Settings tab of the mod's page in the
[mod catalog](https://github.com/jmars125/xcx-recomp/blob/master/docs/mod-catalog.md) (F1 > Mods > Open the Mod Catalog, then the mod's card).

While the mod is off, its settings stay visible but greyed; their values are kept. A Lua mod's settings show once its
script runs, which starts with the game.

## A page in mod.json

The traveling cook in this page's examples, who visits New LA, is made up.

```json
{
  "id": "traveling-cook",
  "settings": {
    "version": 2, "id": "options", "title": "Traveling cook",
    "description": "When a cook comes to New LA.",
    "sections": [
      {"id": "visits", "title": "Visits", "fields": [
        {"id": "cook", "type": "enum", "default": "evenings", "label": "The cook",
         "description": "When the cook is in the city.",
         "options": [
           {"id": "evenings", "label": "Comes in the evening", "description": "From dusk to midnight."},
           {"id": "never", "label": "Never comes"}]},
        {"id": "stall", "type": "bool", "default": true, "label": "Market stall",
         "shown_when": "cook=evenings", "applies": "next-start"}
      ]}
    ],
    "text": {
      "fr": {"title": "Cuisinier ambulant", "cook": "Le cuisinier", "cook.desc": "Quand le cuisinier est en ville."},
      "de": {"cook": "Der Koch"}
    }
  }
}
```

### The page

| Key | |
|---|---|
| `version` | `2` (or `1`, below). A build that reads only older versions refuses a newer page with "needs a newer build". |
| `id` | the page's id. |
| `title` | its title, shown above the rows. |
| `description` | optional: a line under the title. |
| `fields` or `sections` | the rows: a list of fields, or 1 to 4 sections, each with `id`, `title`, optional `description` and its own `fields`. A page holds 8 fields at most, sections included. |
| `text` | optional: translations, below. |
| `actions` | Lua pages only (buttons with a handler, [lua-mods.md](lua-mods.md)); a version 2 page in `mod.json` refuses it, version 1 ignores it. |

### Fields

| Key | |
|---|---|
| `id`, `label` | the field's id and its label. |
| `type` | `bool` (a switch, `default` true or false), `integer` (a slider: `min`, `max`, `default`, whole numbers within ±1,000,000) or `enum` (a list: 2 to 8 `options`, each with `id`, `label` and an optional `description`; `default` is an option id). |
| `description` | optional: a greyed line under the row, also its tooltip. An enum shows the chosen option's description too. |
| `applies` | optional: `live` (the default) or `next-start`. A next-start field says "Applies at the next start of the game" under its row, and the mod reads the value the page had when the game started until the next start; on a page that a script registers, the value from when the script last started. |
| `shown_when` | optional: `"<field>=<option>"` or `"<field>=true"` / `"=false"`, naming an earlier enum or bool field. The row shows only while that field holds that value: for choices that only mean something under another one. Its value is kept while it is hidden. |
| `aliases` | optional: up to 8 other words for this setting, each at most 32 bytes, as `["zoom", "fov"]`. An enum with an option whose id is `aliases` can't have any. They also find this setting in the Mod Catalog's search (F1 > Mods). |
| `needs` | optional: a mod this setting needs, as `"weather-core"` or `"weather-core>=2.0"`. The row is grayed, with the reason, while that mod is off or missing. |

Builds from before `aliases` or `needs` refuse a version 2 page that has it, and one with translated words (`<field>.aliases`,
below). If your page should work there too, write them as `x-aliases` and `x-needs` and leave the translated words out.

Ids are lower case letters first, then letters, digits, `_`, `-` or `.`, at most 64 bytes; a version 2 page's ids
have no `.`, which joins the keys of its texts (below). `title` and `desc` are kept
for the page's own texts, so no field, option or section may use them. Field ids are unique on the page and differ
from the section ids. Labels and titles are one line of UTF-8 text of at most 96 bytes; descriptions at most 400 bytes.

### Translations

`text` maps a language code (as the menu's: `fr`, `zh-Hans`, ...) to that language's texts, by key:

| Key | Text |
|---|---|
| `title`, `desc` | the page's title and description |
| `<field>`, `<field>.desc` | a field's label and description |
| `<field>.<option>`, `<field>.<option>.desc` | an option's label and description |
| `<field>.aliases` | a field's other words, a list as in the field itself: `"fov.aliases": ["champ", "vue"]` under `fr`. For an enum with an option `aliases` it is that option's label. |
| `<section>`, `<section>.desc` | a section's title and description |

A text missing in the menu's language shows in English. Translated labels may be 192 bytes, descriptions 800 bytes
(Chinese, Japanese and Korean letters take three bytes each). English is the page itself, never a `text` entry.

### Version 2 refuses what it doesn't know

A version 2 page with a key this build doesn't know is refused whole, with the key and where it is ("sections[0].
fields[1]: unknown key "colour""), so that an older build never shows a page whose meaning it would get wrong. Keys
starting with `x-` are free for the author's own notes, anywhere on the page. A refused page shows its reason in red
on the mod's **Settings** tab and in the log; the mod itself still loads, and `@setting:` options of it are not given.
[`--check-mod`](mods/06-test-your-mod.md#check-the-files) finds such a key, with its line, without starting the game.

Version 1 pages (the Lua format since the first Lua mods) stay accepted, in `mod.json` too: they have no descriptions,
sections, translations, `applies`, `shown_when`, `aliases` or `needs`, and they ignore keys they don't know.

A mod whose page matters can require the capability `settings-pages` (`"requires": ["settings-pages"]`,
`docs/mod-state.md`, "Mods that need a capability"): a build older than settings pages in `mod.json` then
leaves the mod out and says so, instead of running it without its page.

## Where the values go

Values are kept per install, beside `xcx.exe` in `mod-settings/<mod folder>.ini`, as Lua mods' have always been
([lua-mods.md](lua-mods.md), "Settings interface v1"). They don't travel with a save. A stored value that no
longer fits the page (a range narrowed, an option removed) goes back to its default, and a note under the page says how
many did. The others are kept, and an option chosen by its id survives reordering. Lines of settings the page no longer
has stay in the file as long as they fit in it (4 KB with the page's own), so going back to an older version of the mod
finds them. When the file can't be read, or isn't a settings file, the page starts from its defaults with a note under it. When `mod-settings` itself is a link to another folder,
nothing is read or written there, and values last until the game closes.

The file changes only when the player changes a setting. Before every save that would lose something of it, the file is
kept as a copy, and the note names the copy: `<mod folder>.ini.bak`, then `.bak2` up to `.bak9` for later losses. A copy
with the same contents is not made twice (files up to 1 MB are compared). With all nine there, `.bak9` is replaced; the others are never overwritten.

### Renaming a setting

Stored values go by the setting's id and the option's id. To change one without losing what players chose, name the old one in
`"was"`, at the top level of `mod.json`:

```json
"was": {
  "settings": {
    "speed": ["pace", "rate"],
    "mode.fast": ["quick"],
    "camera": [{"key": "free-camera", "values": {"false": "fixed", "true": "free"}}]
  }
}
```

| Entry | Means |
|---|---|
| `"speed": ["pace", "rate"]` | the setting `speed` was `pace`, and before that `rate` |
| `"mode.fast": ["quick"]` | the option `fast` of the setting `mode` was `quick` |
| `"camera": [{"key": ..., "values": ...}]` | `camera` was `free-camera`, with other values: each old value and what it is now |

- The newest old name comes first, at most eight for each setting or option, and at most 16 `values`.
- A name in use can't be an old name too, with one exception: a setting may name itself, for stored values that no longer fit
  it. With `"speed": ["speed"]` a number outside a narrowed range goes to its nearest end and not to the default. With
  `"camera": [{"key": "camera", "values": {"true": "free"}}]` a setting that was a switch and is now a list keeps the choice.
- Don't use an old id again for something else, and don't rename a setting back: the line stored under that id is still in
  the player's file and would count as its value.
- A setting's old lines stay in the player's file (within its 4 KB), so the version before still finds them. A renamed
  option, or a value changed because the setting names itself, has the setting's one line: the next save rewrites it, and
  the copy made before that save keeps the old one.
- A mistake costs only that entry, and a setting or option listed twice counts once, the first. The log names each entry
  that is left out and says why, up to 20 of them. A `mod.json` that can't be read to its end gives no old names.

This works for a settings page in `mod.json` and for one a script registers; `"was"` is in the mod's `mod.json` either way.
It covers settings only: a mod can't change its own id this way.

### Feeding a feature: `@setting:` in options

A mod passes a value to a built-in feature through `options` (`docs/mod-flag-answers.md`, "Options
for features"). In place of a number, an option can name a field of the mod's own page:

```json
"features": ["example.extra-rules"],
"options": {"example.extra-rules": {"pace": "@setting:pace", "brisk": "@setting:pace=brisk", "caps": "@setting:caps"}}
```

- `"@setting:<field>"`: a bool's 0 or 1, an integer's value, an enum's option index (0 for the first).
- `"@setting:<field>=<option>"`: 1 while an enum field holds that option, else 0 (for a bool, `=true` or `=false`).
- The feature reads the value each time it asks (`mod_state_option`), so a live field reaches it as soon as the
  player changes it, and the feature decides when it asks again. A next-start field gives the value the game started
  with.
- An option naming a field the page doesn't have (or a page that is refused) is not given: the feature keeps its
  default, and the log says why once.
- `@setting:` reads the `mod.json` page only, never a page a Lua mod registers.

### Conditions that follow a setting: `@setting:` in flags

A data mod's tables can ask the page too. A flag declared with `"answer": "@setting:<field>"` or
`"@setting:<field>=<option>"` (`docs/mod-flag-answers.md`) is answered from the page at every test of
it: the same values as an option above, read when the game asks. The game's conditions (`FLD_ConditionList_Flag`,
checked through `FLD_GameCondition`) test their flags at every check, so a condition on such a flag follows the
player's choice at its next check, without a restart.

```json
"requires": ["setting-flags"],
"flags": [{ "name": "cook-evenings", "type": 1, "answer": "@setting:cook=evenings" }],
"settings": { "version": 2, "id": "options", "title": "Traveling cook", "fields": [
  { "id": "cook", "type": "enum", "default": "evenings", "label": "The cook",
    "options": [{ "id": "evenings", "label": "Comes in the evening" }, { "id": "never", "label": "Never comes" }] } ] }
```

In a table, write the same text in the flag's cell: `"@setting:cook=evenings"` is the number of the flag declared with that
answer, the same as `"@flag:cook-evenings"` (`docs/mod-ids.md`, "Names in place of numbers"):

```json
{ "patch": true, "rows": [
  { "$name": "flag/cook-offer", "<AA0F6D4E>": 1, "<9A0D5941>": "@setting:cook=evenings", "<F3FAE174>": 1 } ] }
```

- The flag must be declared: a cell `"@setting:..."` that no flag of the mod's `mod.json` answers is the field's value
  when a next-start field has that name ("Table values from a setting" below), and otherwise leaves its table out,
  with a line that names both fixes. The answer is at most 63 bytes, so the field id (with `=<option>`) is at most 54.
- The condition row names the flag by its type and number: its type column (`<AA0F6D4E>` above) must be the flag's
  `type`, its flag column (`<9A0D5941>`) holds the `@setting:` text, and `<F3FAE174>` is the lowest value that holds.
  The flag reads the field's value whole, not cut to the bits of its `type`; a value below 0 reads as a large number.
- A set of such a flag (an event script setting it) changes nothing and is never stored: the page answers.
- A field or option the page doesn't have (or a page that is refused, or a mod whose page can't be read) reads 0, with
  one log line per answer text.
- A next-start field (`"applies": "next-start"`) answers the value the game started with.
- `setting-flags` in `requires` keeps the mod off a build that doesn't answer flags this way: it would read 0 there.

**Offer conditions only.** A setting can change mid-play, so a condition on it can turn false while the player is in
the middle of what it allowed. Use it where the game decides whether to offer or show something (the condition of a
mission's offer, an NPC's appearance before the player talks to them, a list entry), never on a condition the game
checks again later to keep a mission, a step or a scene going. Where one row is both (the game checks the offer
condition again while the mission runs), write it as "the setting, or already taken": two condition rows, one on the
setting and one on the flag the mission sets when taken, so turning the setting off stops new offers and leaves taken
ones alone. A list the game builds once and keeps (a mission board while it is open) shows a change the next time the
game builds it. A check made while the player changes the setting may read some rows before the change and some after
(a slider passes through each value as it moves); the next check reads them all anew.

## Settings the game reads at the start

The game reads its data tables and most of its files once, when it starts. A setting that changes them (a timer's
length in a table, a scene that differs between two file sets) is a `next-start` field, and it reaches the files in
one of two ways: a table value taken from the setting, or a variant, a second set of the mod's files. Both read the
value the page had when the game started; a field that applies `live` can't feed either. While the field's value
differs from the one the game started with, its row is marked **Next start** and its description says "Changed: takes
effect at the next start of the game", in place of "Applies at the next start of the game".

### Table values from a setting

In a JSON table of only some rows (`bdat/<file>/<table>.json`, `docs/bdat-merge.md`), a number cell can
name a field of the mod's own page, as an option does:

```json
{"patch": true, "rows": [{"$id": 12, "Time": "@setting:timer", "Hard": "@setting:mode=wiiu"}]}
```

- `"@setting:<field>"`: a bool's 0 or 1, an integer's value, an enum's option index (0 for the first).
- `"@setting:<field>=<option>"`: 1 while an enum field holds that option, else 0 (for a bool, `=true` or `=false`).
- A cell whose text is the `answer` of a flag the mod declares is that flag's number ("Conditions that follow a
  setting" above), not the value: declare such a flag only where the table wants the flag.
- The field applies at the next start. Integer and float columns take it; a column of text or hashes refuses it.
- Every value the field can hold must fit the column: an integer field from 0 to 300 can't stand in a one-byte
  column, even while it holds 3, so another choice on the page never turns a working cell into one that is left out.
- A cell the merge can't use (no such field, a live one, a value that doesn't fit) is left out as any change that
  doesn't fit, with the reason in the merge's report; an all-or-nothing mod is then refused.
- The value is part of what the merge is made from: a start with another value makes the table again. A merge
  made ahead while the F1 menu is open uses the values this run started with, so after a `next-start` field changes, the next
  start merges that mod's tables again.

### Variants

A variant is another folder of the mod's files, laid out as `romfs/` is, used on top of `romfs/` while a setting
holds:

```json
"variants": [
  {"when": "timer=wiiu", "romfs": "variants/timer-wiiu"},
  {"when": "stall=true", "romfs": "variants/stall"}
]
```

- `when`: `"<field>=<option>"` for an enum, `"<field>=true"` or `"=false"` for a bool, naming a `next-start` field of
  the mod's page. An integer field can't pick a variant.
- `romfs`: a folder in the mod's `variants/` folder, `variants/<name>` (up to 3 parts below `variants/`, 99 bytes in
  all): lower case letters, digits, `.`, `_` and `-`, each part starting with a letter or digit and not ending in `.`,
  and no Windows device name (`con`, `aux`, `nul`, `prn`, `com1`, `lpt1` ...). Each part must be a real folder, not a
  link. XCX Setup and the Mod Catalog install `variants/` beside `romfs/`; with a Setup from before variants,
  copy the folder into the mod's folder by hand.
- While the setting holds at the start, the variant's files are served in place of `romfs/`'s files of the same path,
  and its other files are added. A JSON table of the variant stands in for `romfs/`'s table of the same name; `romfs/`'s
  other tables of that file are merged with it as usual. Two variants that hold at once: the earlier one's file wins.
- Up to 8 variants; keys other than `when` and `romfs` are refused, except `x-` ones (the author's notes).
- A mod whose every file is a variant's may leave out `romfs/`.
- A variant's files follow the same rules as `romfs/`'s: what a mod adds goes by name alone (`docs/mod-ids.md`),
  whether the variant is picked now or not.
- The log says which variants a start uses ("romfs mods: <mod>: variant <folder> used").

A mod with variants or `@setting:` cells should require the capability `setting-variants` (`"requires":
["setting-variants"]`): a build from before them would ignore `variants` and serve `romfs/` alone, and leave such
cells out.

A variant that can't be used leaves the whole mod out, all or nothing or not, with the reason in red under its row on the Load order tab, on the mod's page,
in `mods/mod-status.txt` and in the start notice: `variants` that is not a list of such objects, a `when` naming a
field the page doesn't have (or a live or integer one, or an option it doesn't have), a page that is refused, or a
folder the mod doesn't have. A mod that uses the wrong files for a setting would be worse than one that waits for a
fix. An all-or-nothing mod is checked with each of its variants over `romfs/`, picked or not, and with the ones this
start picks together (`docs/mod-all-or-nothing.md`): a choice on the page can make it refuse only when two variants it
picks at once clash, and the reason names them.

### A Lua mod with a mod.json page

A Lua package whose folder also has a `mod.json` page uses that page: `host.settings.register` is then refused ("this
mod's settings come from its mod.json"), and `host.settings.get` reads the page's values. While the mod is on,
the player can change the page's rows even when the script is stopped or waits for a restart. The line the script sets with
`host.ui.status`, and the game's notes about the script (events it missed, a newer build it needs), show under them. In this version such a mod
gets no `settings.changed` event; it reads the value when it needs it. A [WebAssembly mod](https://github.com/jmars125/xcx-recomp/blob/master/docs/wasm-mods.md) hears `on_settings_changed`.

The `settings-pages` capability can't keep a Lua mod off an older build: Lua packages don't read `mod.json`'s
`requires`. On a build without version 2, `host.settings.register{version=2}` fails the mod's start with "unsupported
settings schema version", and `host.settings.get` finds no field for a `mod.json` page.

## Limits

Up to 1024 game-file mods with pages in their mod.json (past that, the page is refused with that reason), and every
Lua mod that runs (64 at most) may have one. Per page: 8 fields, 4 sections, 8 options per enum, 8 languages in
`text`, 4096 JSON values in all. A `mod.json` is read up to 1 MB and 32 levels deep (a Lua table: 8 levels); a
`mod.json` without `settings` is never refused for its size or for JSON this reader can't follow.

## For runtime code

| File | What it holds |
|---|---|
| `runtime/mod_page.c` | the validator for both sources (`mod_page_read`), the reader of `mod.json`'s page (`mod_page_from_json`), and the page texts by mod (`mod_ui_text`) |
| `runtime/mod_data_pages.c` | game-file mods' pages: read on first use, read again when the menu shows the mod and its `mod.json` changed; `mod_data_page_value` gives `@setting:` options and Lua's `host.settings.get` their values |
| `runtime/mod_settings.c` | the stored values: read against the page one by one, saved with the lines the page doesn't have, copied before every save that loses something |
| `runtime/mod_was.c` | `was` in `mod.json`: the old names of settings and options, used when the stored values are read; `runtime/folder_json.c` reads the JSON |
| `runtime/mod_state.c` | `variants` in `mod.json` (`read_variants`), whether a variant holds at this start (`mod_state_variants`, declared in `runtime/mod_variants.h`), the `@setting:` values for data tables (`mod_state_setting_values`) |
| `runtime/romfs_mods.c` | the variants that hold walked before `romfs/` in the map of the mods' files (`rebuild`) |
| `runtime/bdat_merge.c` | `@setting:` in a number cell (`setting_of`); `runtime/bdat_merge_serve.c` puts the values in the merge's keys |
| `runtime/mod_whole.c` | a variant that can't be used (`MOD_WHOLE_VARIANTS`), and an all-or-nothing mod's files checked with each variant and with the ones a start picks together |
| `runtime/romfs_mods.c` | the variants a start picks, walked before `romfs/` (`rebuild`) |
| `runtime/mod_strict.c` | names only, for `romfs/` and every variant (`mod_strict_refused`) |
| `runtime/mod_runtime.c` | Lua's `host.settings.register`: version 1 as before, version 2 through `mod_page_read` |
| `runtime/ui/mods_page.cpp` | `settings_rows`, the one drawing of a page for both |
