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
the list, asks for an install, or refuses. The next set confirms or reverts what the player saw.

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
| `mod_catalog_docs.c` | README and CHANGELOG, as a safe subset of Markdown |
| `mod_catalog_category.c` | the categories: which ids there are |
| `mod_catalog_query.c` | filter, sort, search |
| `mod_catalog_deps.c`, `mod_catalog_version.c` | what needs what, version ranges, the plan behind the box that asks |
| `mod_catalog_features.c` | whether the code of our own mods works on this version of the game |
| `mod_catalog_media.c`, `_paths.c`, `_remote.c` | picture limits and reading, paths, and the library's pictures by address |
| `mod_language.c` | the line for a mod whose text is of one language only |
| `mod_catalog_text.c` | text, names and JSON for the catalog's files |
| `mod_catalog_notes.c` | how the notes on a mod's own files read |
| `mod_catalog_need.c`, `_queue.c`, `_many.c` | what comes along with a mod, the line of installs, several at once |
| `mod_journal.c` | what changes at the next start, and the version kept to go back to |
| `mod_catalog_news.c` | the changelog of an update before it is installed |
| `mod_catalog_job.c` | installs, updates and removals: what the library does with a row, its texts, and the reasons it gives |
| `mod_catalog_known.c` | mods that aren't for co-op and whose own files don't say so, by id, page and files |
| `mod_catalog_running.c` | what runs in this start: a cheat for achievements, a mod that isn't for co-op |
| `mod_library.c`, `mod_fetch.c` | the library's index, placing and removing mods, the `mods` folder |
| `mod_catalog_restart.c` | what waits for a restart (switches, updates, the load order, settings read at the start), and the restart itself |
| `mod_catalog_dump.c` | the list in the log, for tests |

| In `runtime/ui/` | Draws |
|---|---|
| `catalog_window.cpp` | the window, the filters, the grid, the box that asks, and the banner on F1 > Mods |
| `catalog_page.cpp`, `catalog_page_parts.h` | a mod's page, and what the files that draw it share |
| `catalog_readme.cpp` | the README on the Overview tab and the changelog on Versions |
| `catalog_settings.cpp` | the Settings tab of a mod's page |
| `catalog_parts.cpp` | the Parts tab, in its place on a mod that comes in parts |
| `catalog_attention.cpp` | the notes there about mods that set the same thing |
| `catalog_tutorial.cpp` | a mod's tutorial, opened by Show me how |
| `catalog_covers.cpp` | loads covers and pictures on a thread, turns them into textures |
| `catalog_queue.cpp`, `catalog_updates.cpp` | the strip of a running install with its questions, and the Updates list |
| `catalog_replace.cpp` | the question before a folder that may be the only copy is replaced |
| `mods_page.cpp`, `catalog_folder.cpp` | F1 > Mods with its mods folder, the notes about that folder (there and in a box of the catalog), and the Load order tab |
| `catalog_restart.cpp` | the restart bar and the question it asks with a save loaded |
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
- **So do READMEs.** `mod_catalog_docs.c` makes blocks of text out of them, with a limit on everything it counts. Nothing in one is
  opened, fetched or run, and its pictures go through the same check.
- **Model code stays plain C**, buildable without the game. That is what lets the tests run in seconds.

## One job at a time

`mod_library.c` has one worker, and it takes one job at a time. Installs and updates go to it through a line
(`mod_catalog_queue.c`): up to 64, one after another, each with the mods it needs (at most 32 together). `cat_get_plan` and
`cat_get_update` (`mod_catalog_need.c`) make the plan the player is asked about, from the library's list; when its turn comes the
plan is made again, and the player is asked once more if it now brings something else. `cat_queue_tick` runs every frame of the
menu's thread, so the line goes on while the catalog is closed. `cat_row_job` gives what the library does with a row, or how the
last job ended.

A mod and what it needs are downloaded and checked first, and only then put in place, what is needed first. One that can't be
moved undoes the others; when the game is ended between two of them, each is whole, but some may be the old version still. A
running mod's folder can't change under it: its new version waits in `mods/.queue`, and the next start puts it in before anything
reads the mods (`mod_journal.c`). What waits together is written down once, and then changes by renames alone, whose folders say
how far it came: a start cut off anywhere is finished by the next one, all of the group or none of it. The version before goes to `mods/.versions`.

`modlib_ask` holds the worker until the player answers whether a folder may be replaced. The question has its box in the menu's
own frame (`catalog_replace_draw` in `ui/menu.cpp`), so it shows wherever the player is by then. A menu that is closed under it
asks again when it opens.

## Where state is kept

Beside `xcx.exe`:

| What | Path |
|---|---|
| The mods the player knows and the version of each they saw last, for NEW and UPDATED | `mod-catalog-seen.txt` |
| The changelog of each mod as the player last read it, for the dot on its tab | `mod-catalog-changelog-seen.txt` |
| Changes that wait for the next start | `mods/.queue/` |
| The version before an update | `mods/.versions/<id>/`, 2 GB in all |
| Downloaded pictures, up to 256 MB: past that the ones fetched longest ago go | `catalog-cache/` |

A folder of the player's that an install replaced goes to `mods/.previous/<id>/`, and nothing of ours deletes it.
So does a version before that isn't as its install left it (`version_discard` in `runtime/mod_journal.c`): an edit in
`mods/.versions` is the player's work too.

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
3. Draw it in `ui/catalog_page.cpp`, or in `card_draw` in `ui/catalog_kit.cpp` when it is on the card itself.
4. The rules the notes for a mod's author go by: `tools/data/mod-check/mod-rules.json`, then `python tools/gen_mod_rules.py`.
5. [mod-catalog-cards.md](mod-catalog-cards.md) and [mod-json.md](mod-json.md).

### A tab on a mod's page

The `TAB_…` list before `PAGE_TABS` in `ui/catalog_page_parts.h`, `page_tabs`, and the buttons in `page_keys` and the footer. Put what
the tab knows in a plain C file, where a test can reach it.

### A block for a mod's README

1. `mod_catalog_docs.h` and `.c`: the marker, and a check that falls back to plain text when the Markdown under it has the wrong
   shape.
2. `ui/catalog_readme.cpp`: a `lay_…` function, called from `lay_doc`.
3. [mod-page.md](mod-page.md). The block has to read well on GitHub too, where its marker is a hidden comment.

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
| `mod_catalog_job_test.py`, `mod_library_keep_test.py` | installs, updates and removals; that no folder of the player's is lost |
| `mod_catalog_queue_test.py`, `mod_catalog_news_test.py`, `mod_journal_test.py` | the line of installs, what is new in an update, going back. The last one ends the process at every step of a change |
| `mod_catalog_running_test.py` | what counts as running: cheats, mods that aren't for co-op |
| `mods_folder_test.py`, `mods_replace_test.py`, `mods_priority_test.py` | the mods folder, the question before a folder is replaced, the Load order tab |
| `mod_catalog_deps_test.py` | dependencies, versions and what a switch brings along |
| `mod_catalog_seen_test.py` | NEW and UPDATED |
| `mod_catalog_media_test.py` | pictures |
| `mod_catalog_features_test.py`, `builtin_mods_test.py` | our own mods |
| `mod_catalog_grid_test.py` | what the window says and does with buttons, without a screen |
| `mod_catalog_page_test.py` | what a mod's page says and does with buttons, and the tutorial |
| `mod_page_card_test.py` | what the page reads of a `mod.json`, and its picture budget |
| `mod_catalog_restart_test.py`, `catalog_restart_bar_test.py` | the restart, and its bar |
| `menu_keys_test.py` | keys on their way into the F1 menu, and typing |
| `menu_text_test.py` | any text |

No test looks at the picture itself, so do that, also at 1280 x 800 and with a controller only.
[Testing a UI change](ui-testing.md) shows how to press buttons and take pictures with a script. `XCX_CATALOG_DUMP=1` writes
every row and setting to the log ([testing.md](testing.md)).
