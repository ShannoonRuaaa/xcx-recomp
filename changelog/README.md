# Changelog entries

Every pull request adds one file here, `changelog/<pull request number>.md`, with the lines it adds to the release
notes. At release time `tools/gather_changelog.py` collects them into the release page and `CHANGELOG.md`.

```
area: Graphics
- A Bloom setting on the Graphics tab (#261, by TechnoOerba)
```

- **File name:** the pull request's number, like `261.md`. Open the pull request first, then add the file in a
  commit to it.
- **First line:** `area:` and one of the areas below.
- **Then one or two lines** (two at most), each starting with `- `: what a player notices, in the words of the release notes. Say
  what is fixed or new, not how ("Crash after landing in the Lin Express mission", not "Re-check a texture's storage
  after an unmap"). Name the setting and its tab for a new setting.
- **Number:** each line ends with a bracket that starts with the pull request's own number, the one in the file name:
  `(#722, by ulvvi)`. The number of a report, request or discussion the change answers may follow it:
  `(#702, #690, by ulvvi and TechnoOerba)`. Leave out the design issue of a bigger feature (label `design`) and pull
  requests it only builds on: the check needs no network, so it can't see what those other numbers are.
- **Credit:** `by <GitHub name>` for a contributor other than the maintainer, inside the same bracket, after the
  numbers. Name who built the change, not who opened the pull request: work carried in from someone else's project
  or branch credits them (`by m90403, WarpedEdge`). Each name credited here is on the F1 menu's Credits tab
  (`runtime/credits.inc`; `tests/credits_test.py` checks it), so a first contribution adds a
  `CREDIT_CONTRIBUTOR` line in the same pull request.
- A pull request that changes nothing a player or mod author notices in the game or Setup uses one of the last two
  areas. A feature that comes with its docs keeps the feature's area.
  - `area: Documentation`: it only changes what `README.md` and the pages under `docs/` say about the game, its features,
    Setup or modding. Code comments may change with them.
  - `area: Internal`: everything else, such as code changes nobody notices yet, builds, tests, developer tools and how
    the project is run (`CONTRIBUTING.md`, `AGENTS.md`, issue and pull request forms, the release process), with the
    pages under `docs/` about those, like `building.md`, `testing.md` and `releasing.md`.

## Highlights

What a release shows in the game's "What's new" window beside its changes (the New features tab, what each person did, the
lines for modders) is in one file here, `changelog/highlights.md`. Whoever makes the release writes it by hand, for players: a theme like co-op is one card,
however many pull requests it took. The release's new mods get into the window by themselves (below).

```
# Lines starting with # are notes for whoever edits this file.

notice: Keep your install folder
Updates use the game files in it.

card: Bloom
setting: XCX_BLOOM
Bright lights glow: windows, lava and Skell engines.

also: More save slots
Thirty of them, ten to a page

mod: Quiet Nights
opens: mod:quiet-nights
by: ExampleDev
category: battle
Fewer enemies on the roads after dark.

person: ExampleDev
The Bloom setting, and rain that no longer flickers.

modders: A mod can have a page of its own in the Mod Catalog.

hide: 412 415b
```

| Block | How many | Its text | Shown as |
|---|---|---|---|
| `notice: <title>` | 1 | 400 characters | a strip at the top, for something every player should know; no button |
| `card: <title>` | 3 | 200 characters | a large card |
| `also: <title>` | any number | 80 characters | a small item under the cards; list every feature |
| `mod: <name>` | any number | 80 characters | a mod on the New mods tab, before those listed by themselves |
| `person: <GitHub name>` | any number, one each | 500 characters | what a contributor did, on the Credits tab |
| `modders: <line>` | any number | one line of 160 characters | a line under "For contributors and modders", the end of Every change |

- Every block is optional, and so is the file: without it the window shows the contributors and the lines by area.
- The text goes under the title, on one line or several. A title has at most 60 characters.
- `setting: <key>` before the text (cards and small items) gives it **Try it**, which opens the F1 menu on that setting.
  The key must have a row in the menu (`runtime/cfg_rows/`), which the check below looks up. A row that only some systems
  show leaves the button with nowhere to go on the others.
- `opens: <window>` in its place gives it a button that opens a window: `catalog` for the Mod Catalog, or on a large card
  `mod:<id>` for a mod's page in it. A game without that window shows the item with no button.
- `opens: split-screen` gives it Try it, which opens the F1 menu on *Add a player on this PC* without pressing it. That row is a
  button, not a setting, so `setting:` can't name it.
- **New mods** need no writing here. `--release` lists the mods that ship with the game (`tools/data/builtin-mods/`) and that
  no earlier release here lists, with the name, line and author from their own files; mods that are only shared code
  (`"library": true`) stay out. A `mod:` block adds one that players get from the library; it needs `opens: mod:<id>` and
  `by: <author>` before its text. A block for a mod that ships replaces the English words of its own files; its words in
  other languages stay as they are (a new name doesn't reach them), and so does its picture. Mods with a block come first, in the order they have here, then the others by name:
  to choose the order, give each its block. `category:` before its text gives one or two of the Mod Catalog's categories
  (`runtime/mod_catalog_category.c`), which its card shows; a mod that ships has them from its own files. The run without
  `--release` prints the names it would list.
- `person: <GitHub name>` sums up what someone did in this release, for players: what is better because of them, not a list of
  pull requests. The name is one that a changelog line of the release credits, spelled as there. Someone who goes by another name
  (`runtime/credits.inc`) is still written by their GitHub name here; the notes show the other. Give everyone credited a
  line: the run without `--release` names those who have none. The tab lists them in the order
  they have here, who contributed the most first: `python tools/gather_changelog.py --sort-people v0.3.0` puts the blocks in that
  order, by commits since the release before this one: those on the release branch when it is the one checked out, else on `master`
  (as pushed to GitHub). Collaborators and contributors are one list here,
  unlike on the F1 menu's Credits tab. Run it again before each candidate and the release. Those
  without a line follow, by how many changelog lines credit them.
- `modders: <line>` is for something in the release that is good to know for people who make mods or work on the
  project: a new way to build a mod, a check, shorter waits. The lines keep their order and show in the window only; the
  release page has its own section ("For contributors", below).
- `hide: <numbers>` leaves changes out of the window's **Every change** tab: `412` all lines of `412.md`, `415a` or `415b`
  only its first or second. It is for lines a player gains nothing from, such as a fix to something that is itself new
  in the release. They stay on the release page and in `CHANGELOG.md`, and their authors among the contributors. It can
  be written more than once, between blocks.
- The notes of a release that is out are never edited to keep these buttons working. When a later change removes or renames
  a setting, the game shows the old item without its button.
- `python tools/gather_changelog.py --check` checks the file and the texts of every mod that ships, and so does CI. `--release` writes it into
  `release-notes.json` and deletes it with the gathered fragments, so the next release picks its own (a candidate, like
  `0.4.0-rc1`, deletes nothing: its release gathers the same files). A notice that still matters then is written again.

A pull request can propose itself: up to two lines between `area:` and the first change line.

```
area: Graphics
highlight: Bloom
setting: XCX_BLOOM
- A Bloom setting on the Graphics tab (#261, by TechnoOerba)
```

A run of `tools/gather_changelog.py` lists the proposals, for whoever writes `highlights.md`; they show nowhere by
themselves. `Documentation` and `Internal` changes cannot be highlights.

Each release's notes also stay here, in `releases/<version>.json`, one file a release that nobody edits afterwards.
`release-notes.json` takes the notes of up to eight earlier releases from them (its `earlier` list, newest first), so a
player who skips a release can still read what it brought. They start with 0.3.0. A patch made on a release branch brings
its file to `master` with the merge back; a release candidate leaves none.

`release-notes.json` holds the version, the highlights, the new mods, the lines by area without numbers and credits, and everyone
credited with `by <name>` once, who contributed the most first. Commit it with the release or candidate: the packages built from its tag carry it,
and Setup turns it into `whats-new.json` in the game folder ([docs/installer.md](../docs/installer.md), "Making a
release").

## Areas

In the order of the release notes:

| Area | For |
|---|---|
| `Crashes` | crashes, hangs, black screens |
| `Graphics` | rendering bugs, graphics settings, ultrawide, HDR, upscalers |
| `Frame rate and pacing` | speed above 30 fps, pacing, VSync, CPU and GPU cost, the fps overlay |
| `Game and menus` | gameplay, the F1 menu and the game's own menus, controls, cheats, audio, languages |
| `Mods` | the mods folder, the Mods tab, mod formats and tools |
| `Setup and install` | Setup, updates, saves and install folders, Linux packages, RecompLauncher |
| `Documentation` | `README.md` and the pages under `docs/` about the game, its features, Setup and modding |
| `Internal` | code changes nobody notices yet, builds, tests, developer tools, how the project is run, and the docs on those |

`Documentation` and `Internal` are not for players: on the release page they are in a collapsed list at the end, in
`CHANGELOG.md` under their own headings, and the game's "What's new" and update windows leave the lists out. Write
an `Internal` line for the people who build the project: what they can do now, or what got faster or safer, not only
what was changed ("Test plans can wait on a line of the game's log", not "Add a regex branch to the plan parser").

## For contributors

The release page has a short section, "For contributors", between the players' part and the collapsed list. It says how
the project's health improved and what that means for people who contribute, or are thinking about it. The game's
update window shows it too, below the players' notes: a player who sees that the project is active may want to join in.
Whoever makes the release writes it from the `Documentation` and `Internal` lines:

- Three to six points, each saying what a contributor gains, with its numbers and credit like any other line.
- Shorter waits, easier testing, clearer guides and safer changes belong there. Housekeeping (merge-backs, version
  bumps) and groundwork nobody can use yet do not.
- Measure a number on release day and compare it with the last release, not with a low point in between.
- End with a link to the contributing guide for people who are new, as a full address
  (`https://github.com/jmars125/xcx-recomp/blob/master/CONTRIBUTING.md`): a relative link does not work on a release page.
  The update window shows only a link's text, so the sentence has to read well without the link.
- A release with nothing to say there leaves the section out; many patches will.

The game's update window shows nothing below the line `<!-- xcx: window end -->`, which the script prints. Keep it below
this section and above the collapsed list and the list of pull requests: the window can't collapse anything. The thanks
to testers and new contributors go above it too. A release with no text above the line needs a sentence there, or the
window shows no notes. The script's reminder to write this section is a comment, so it does not count.

## Release notes

```sh
python tools/gather_changelog.py                   # the notes for everything not released yet
python tools/gather_changelog.py --since <tag>     # only what was added since a tag, for a test build (needs git)
python tools/gather_changelog.py --release 0.1.23  # also add them to CHANGELOG.md and delete the files
python tools/gather_changelog.py --check           # check the files' format and closing brackets
```

CI checks every file in this folder through `tests/changelog_test.py`, so a malformed entry fails its pull request;
for a wrong closing bracket the error shows the one to type.
`--release` refuses a version `CHANGELOG.md` already has, and changes nothing when any file is malformed.

The output is a starting point: edit it on the release page as needed. The Credits tab (`runtime/credits.inc`) is
brought up to date before the first candidate, as it is part of the game ([docs/releasing.md](../docs/releasing.md)).
