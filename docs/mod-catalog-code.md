# The Mod Catalog's code

For people who change the catalog itself: how the pieces fit, where state is kept, and which files a new filter or category
touches. Players want [the Mod Catalog](mod-catalog.md), and mod authors [Making mods](mods/README.md).

## How a mod reaches the screen

```text
mods/ folder, library index ── mod_library.c ──┐
Lua mods, game-file mods, settings, language ──┼─► mod_catalog_source.c ─► a set of CatRow
what our code can run on (CAT_FEATURE) ────────┘      (its own thread)          │
                                                                                ▼ cat_refresh, menu thread
                                                 ui/catalog_window.cpp ◄─ mod_catalog_query.c
                                                       the grid              filter, sort, search
```

1. **The source** (`mod_catalog_source.c`) runs on a thread of its own, "mod catalog". It gathers everything known about each mod
   into a **`CatRow`** (`mod_catalog.h`): texts, pictures, flags, health, what it needs. A row is a plain copy. It holds no
   pointers into Lua, the game or ImGui, so the menu can read it at any time.
2. **The menu** takes the newest finished set once a frame with `cat_refresh`. It never sees a set that is half built.
3. **The query** (`mod_catalog_query.c`) picks and orders the rows. It is plain C with no drawing in it.
4. **The window** (`ui/catalog_window.cpp`) draws them with the pieces of `ui/catalog_kit.cpp`.

**A switch goes the other way.** `cat_plan_toggle` first lists what else changes, for the box that asks. Then `cat_set_on`
changes the menu's own copy at once, so the switch moves without a wait, and passes the change to the source. The source writes
the list or refuses. The next set confirms or reverts what the player saw.

**Closed, it costs nothing to speak of.** The source rebuilds only while somebody takes rows: three seconds after the last
`cat_refresh` its thread sleeps until somebody asks again. The rows live in memory for the whole run.

The catalog is a window of our own and not a screen of the game's, because the game has none for mods.

## The files

| In `runtime/` | Does |
|---|---|
| `mod_catalog.c`, `.h` | the current rows and the calls the menu uses |
| `mod_catalog_source.c` | builds the rows, carries out switches |
| `mod_catalog_seen.c` | which mods the player knows, and at which version: for NEW and UPDATED |
| `mod_catalog_card.c` | reads a `mod.json` for the catalog: card, scope, co-op, dependencies, credits |
| `mod_catalog_category.c` | the categories: which ids there are |
| `mod_catalog_query.c` | filter, sort, search |
| `mod_catalog_deps.c`, `mod_catalog_version.c` | what needs what, version ranges, the plan behind the box that asks |
| `mod_catalog_features.c` | whether the code of our own mods works on this version of the game |
| `mod_catalog_media.c`, `_paths.c`, `_remote.c` | picture limits and reading, paths, and the library's pictures by address |
| `mod_catalog_notes.c` | how the notes on a mod's own files read |
| `mod_catalog_dump.c` | the list in the log, for tests |

| In `runtime/ui/` | Draws |
|---|---|
| `catalog_window.cpp` | the window, the filters, the grid, the box that asks, and the banner on F1 > Mods |
| `catalog_covers.cpp` | loads covers on a thread, turns them into textures |
| `catalog_kit.cpp` | the shared pieces: cards, chips, lists, boxes, the pattern of a card without a cover |

The build compiles every file in the two folders, so a new one needs no list there. Tests name the files they compile,
so a new file that `mod_catalog.c` or the source uses also goes into those lists.

## Rules to keep

- **The menu thread never waits.** Network, picture loading and long comparisons have threads. Nothing that takes a noticeable
  time belongs in `ui/`.
- **`cat_…` calls are for the menu thread** unless the header says otherwise.
- **The source's thread has a small stack**, so large arrays there are `static` or allocated.
- **A bad card never costs a mod its row.** Drop the value, write one line to the log, go on.
- **Ids stay.** Saves and settings refer to mods and settings by id. The old category ids `progress` and `content` are still
  read for that reason.
- **Write player state with `plat_file_write_atomic`**, so a crash leaves the old file or the new one.
- **Pictures come from strangers.** `mod_catalog_media.c` checks a file's kind, size and dimensions before the decoder
  (`third_party/stb`) sees it.
- **Model code stays plain C**, buildable without the game. That is what lets the tests run in seconds.

## Where state is kept

Beside `xcx.exe`:

| What | Path |
|---|---|
| The mods the player knows and the version of each they saw last, for NEW and UPDATED | `mod-catalog-seen.txt` |
| Downloaded pictures, up to 256 MB: past that the ones fetched longest ago go | `catalog-cache/` |

Which mods are on is in the `mods` folder's `enabled.txt` (script mods) and `romfs-enabled.txt` (game-file mods, in load order).
The sort order lasts until the game closes. The filters and the search start afresh each time the catalog opens.

## Adding things

Every text the player sees starts with an id in `ui_text.h` and its words in the tables of `ui_text.c`: English and
Simplified Chinese. The other menu languages show English until somebody translates it.

### A filter

A chip is a bit in a mask:

1. `mod_catalog.h`: a `CAT_CHIP_…` bit, and `CAT_CHIP_COUNT`.
2. `mod_catalog_query.c`, `pass_chip`: which rows pass.
3. `ui/catalog_window.cpp`, `kChips`: its place and text.

A pick list, like Category, is a field of `CatFilter` with its test in `pass` and its list in `filter_pickers`. `CatFilter` is
filled by position in several places, so add the field at the end.

### A sort order

A value in `CatSort` before `CAT_SORT_COUNT`, its comparison in `cmp`, and its text in `kSorts`. If you forget the text, it still
compiles and shows the wrong words. `Default` goes by a mod's own state, never by who made it.

### A category

1. `mod_catalog.h`: before `CAT_CATEGORY_COUNT`.
2. `mod_catalog_category.c`, `kCategoryIds`: the same place in the list.
3. `ui_text.h`: `UI_CAT_CATEGORY_…`, again in the same order, because the menu counts from the first.
4. The list in [mod-catalog-cards.md](mod-catalog-cards.md) and in [mod-json.md](mod-json.md#card).

### A key on the card

1. A field in `CatRow`, with a size.
2. `mod_catalog_card.c`: read it, check it, and give it a default in `cat_card_defaults`.
3. `card_draw` in `ui/catalog_kit.cpp`, when the grid shows it.
4. [mod-catalog-cards.md](mod-catalog-cards.md) and [mod-json.md](mod-json.md).

## Checking a change

The tests need Python and clang, and no game:

```text
python tests/mod_catalog_test.py -v
python tools/ci_tests.py
```

Set `XCX_CLANG` to your `clang.exe` when it isn't on the path. **Without clang many of these tests skip and still end in
"OK"**, so read the count of skipped tests.

| Test | When you change |
|---|---|
| `mod_catalog_test.py` | filter, sort, search |
| `mod_card_test.py`, `mod_catalog_card_test.py` | the card reader, or how a row is built |
| `mod_catalog_avail_test.py` | the library's mods in the list |
| `mod_catalog_deps_test.py` | dependencies, versions and what a switch brings along |
| `mod_catalog_seen_test.py` | NEW and UPDATED |
| `mod_catalog_media_test.py` | pictures |
| `mod_catalog_features_test.py`, `builtin_mods_test.py` | our own mods |
| `mod_catalog_grid_test.py` | what the window says and does with buttons, without a screen |
| `menu_keys_test.py` | keys on their way into the F1 menu, and typing |
| `menu_text_test.py` | any text |

No test looks at the picture itself, so do that, also at 1280 x 800 and with a controller only.
[Testing a UI change](ui-testing.md) shows how to press buttons and take pictures with a script. `XCX_CATALOG_DUMP=1` writes
every row and setting to the log ([testing.md](testing.md)).
