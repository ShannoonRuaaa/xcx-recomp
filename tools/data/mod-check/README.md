# What the game takes in a mod's files

One place for the rules of `mod.json` and `mod.ini`, for the notes `xcx.exe --check-mod` gives a mod's author
(`runtime/mod_notes.c`). The files that read a mod for real decide what loads. This folder only tells, and the
examples prove that it tells the truth.

| File | What it is |
|---|---|
| `mod-rules.json` | Keys, types, limits, words, and what the game does with a mistake |
| `cases/` | Example mods with what the game and Setup make of them |

After a change to the rules: `python tools/gen_mod_rules.py` (writes `runtime/mod_notes_rules.inc`), then
`python tests/mod_rules_table_test.py`, `tests/mod_notes_test.py` and `tests/mod_check_test.py`.

## mod-rules.json

A type says what a value may be. `files` names the type each file starts with.

| Key of a type | Meaning |
|---|---|
| `kind` | `text`, `word` (one of `words`), `first-word` (the first word of a text is one of `words`), `id`, `name`, `bool`, `whole`, `list`, `object` (known keys), `map` (keys of the author's own), and kinds with a grammar in code: `tag`, `link`, `picture`, `category`, `answer`, `when`, `folder`, `versions`, `script`, `option`, `settings` |
| `wrong`, `over` | What the game does with a value that is something else, and with one that is too long or too many |
| `unknown` | What it does with a key it doesn't know. Without it, the key is skipped |
| `x-keys` | `true`: keys that start with `x-` are the author's own even so |
| `min`, `max` | `whole`: the range (`"u32"`: the whole 32 bits). Texts: `max` bytes, `min` 1: not empty. Lists and maps: entries |
| `words` | A list, or the name of one in the file's `words` |
| `item`, `keys` | The type of a list's or map's values; an object's keys |
| `text`, `object` | The type that counts instead when the value is a text or an object |
| `languages`, `names` | `true`: a map's keys are language codes, or names |

A key has `takes` (its type), `need` (it must be there), `once` (a second one is refused) and `number` (a number of its own,
where the name is enough: the mod is left out).

The effects, from least to most: `none`, `cut`, `default`, `value`, `entry`, `saves`, `settings`, `rules`, `names`, `script`,
`file`, `mod`. A note can also say `all-but-script`: `file`, of a mod whose script runs all the same. `runtime/mod_notes.h` says what each means.

Keys named `x-note` are comments.

What a table can't say (`shown_when`, a rule's lines, ranges between two keys) is left to the game's own readers, and needs an example that
is right and one that is wrong.

## cases/

`<case>/mod/` is the mod's folder, `<case>/case.json` what should come of it:

| Key | Meaning |
|---|---|
| `about` | The mistake, or that there is none |
| `folder` | The folder's name, `reef` without it |
| `pad` | Files made this many bytes long, so big files stay out of the repository |
| `game` | What the game does with its parts, where that isn't the usual: `whole`, `names`, `rules`, `page`, `was`, `card`, `script` are `used`, `none` or `lost` (`was`: some of its entries); `coop` is what the card's reader makes of it |
| `notes` | The author's notes: `<severity> <code> <effect> <file>:<line> <key>`, never the sentence |
| `setup` | What XCX Setup makes of it: `kind`, and `saves`, whose saves need the mod. Not every example has it |
