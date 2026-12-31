# Settings rows

Every setting the runtime knows has one row here: its key, its `xcx.ini` section and, for a setting the F1 menu
shows, its default, its values and whether it applies at once. `runtime/cfg.c` collects the rows into its table
(`cfg_meta`, `cfg_value`, `cfg_bool`, ...); `tools/build_game.py` writes `cfg_rows_list.h`, an `#include` of every
`*.inc` file here in file-name order (`tools/cfg_rows.py`).

One file per area or feature, so two changes that add settings touch different files. A new feature with settings of
its own adds its own file (`shadows.inc`, `mod_state.inc`) rather than lines in a shared one; nothing else lists the
files.

A file named `test_<feature>.inc` holds test hook keys ([docs/testing.md](../../docs/testing.md)): setting any of them
turns the test hooks on for that run (`runtime/test_hooks.c` collects them from `test_keys_list.h`, which
`tools/cfg_rows.py` writes beside `cfg_rows_list.h`).

## Rows

```c
CFG_KEY("NAME")                                   // a name the runtime reads; no section, no menu row
CFG_INI("NAME", "section")                        // also an xcx.ini section, no menu row (the bind_ keys)
CFG_ROW("NAME", "section", "default", "values", LIVE)   // a setting the menu shows
```

- The key is upper case, without `XCX_`. The environment variable is `XCX_NAME`; in `xcx.ini` the key may be written in
  any case, with or without the prefix (lower case by convention).
- The section is where `cfg_set` writes a key the player's `xcx.ini` lacks: one of `xcx.ini.example`'s sections
  (`tests/ini_sections_test.py`). `NULL` for none.
- `default`: what `cfg_value` returns when the key is unset; `""` for a setting with no fixed default (the consumer
  reads `cfg_get` and keeps an "unset" branch).
- `values`: `"0|1"`, `"mailbox|fifo|immediate"`, a range `"0..300"`, or `NULL` for free text.
- `LIVE`: applies at once; `RESTART`: read at start (the menu says "after restart").
- Each line is one row; `//` comments may follow it or stand on their own line. Nothing else goes in these files: the
  tests read them as the compiler does.

A key read with `cfg_value`, `cfg_int`, `cfg_double` or `cfg_bool`, or shown by a menu row, needs a `CFG_ROW` (without
one, `cfg_value` stops the game with "has no row in the settings table"). A key read with `cfg_get` needs at least a
`CFG_KEY`, or its `xcx.ini` line is logged as unknown. The patch sets' keys in `generated/` are rows here too (not Dawn
and dusk's four, whose sets follow its settings alone from `dawn_dusk.c` `rt_dawn_dusk_init` on).

## Credits

Under each `CFG_ROW` (test rows aside), a credit line names who built it. The F1 menu shows it dimmed under the
setting's description ("Added by jmars125 · based on TotK Recomp"), and the Credits tab lists the people
(`runtime/credits.h`, `runtime/credits.inc`).

```c
CFG_CREDIT("KEY", NULL, "name", NULL)                     // the row: "Added by name"
CFG_CREDIT("KEY", NULL, "name", "TotK Recomp")            // code that came from another project: "... · based on TotK Recomp"
CFG_CREDIT("KEY", "value", "lead|other", NULL)            // one value of its own: "<value's name> by lead and other"
                                                          // (rows the menu draws as a list of values)
CFG_CREDIT_PARTS("KEY", "value", "value1|value2")         // a value made of other values: their credits, one after the other
```

- Names are GitHub names, joined by `|`, the lead first (at most 16, each under 40 characters). Each one is a
  `CREDIT_COLLABORATOR` or `CREDIT_CONTRIBUTOR` in `runtime/credits.inc` with a line on what they built, best in
  their own words; `python tools/credits.py --write` then updates the README's People section. Each release brings the
  lines and their order up to date ([docs/releasing.md](../../docs/releasing.md)).
- Someone who goes by another name than their GitHub one has a `CREDIT_CONTRIBUTOR_AS` line with both: credit lines and
  the changelog still take the GitHub name; a setting's line shows the other (1 to 39 bytes), and the Credits tab and
  the README show both.
- Credit the person who built it, not the one who opened the pull request: code ported or reworked from someone else's
  names them in the line (and `Co-authored-by:` in the commits). A tool that wrote the code is never the credit.
- An add-on that serves a value can give its own credit for it, which wins over the value's line (Online mode's
  Co-op: `OnlineAddon.credit`, [docs/sim-online/coop.md](../../docs/sim-online/coop.md)).
- Never move someone's credit to anyone else, except when they agree to hand it over. What a person's line in
  `runtime/credits.inc` says may change without asking, as long as it stays true to what they built.
- Test rows (`test_*.inc`) take none.

## Checks

- `python tests/cfg_rows_test.py`: every row parses, no key has two rows, and every key the code in `runtime/` reads
  through the settings functions or a menu row has the row it needs. No game files.
- `python tests/ini_sections_test.py`: the sections agree with `xcx.ini.example`.
- `python tests/credits_test.py`: every menu setting has a credit line, each names a real row, value and person, and
  the README's People section matches `runtime/credits.inc` (`tools/credits.py`).
- `python tests/cfg_rows_identity.py REV`: the table, `xcx.ini.example`'s layout and the menu's row order of `REV`
  against the working tree, for a change meant to keep them (needs clang).
