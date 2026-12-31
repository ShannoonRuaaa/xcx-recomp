# Installer

A public release that turns the player's own game files into a playable XCX folder. The release carries no game
data and no code derived from the game: the installer builds the game on the player's machine. The installed folder
holds only the game; the installer and its tools stay outside it.

## What the player does

1. Downloads Setup from GitHub Releases: on Windows `XCX-Setup-<version>-windows.zip`, unpacks it anywhere and starts
   `XCX-Setup.exe`; on Linux `XCX-Setup-<version>-linux.AppImage`, makes it executable and starts it ("Linux release").
2. Picks:
   - the 2.0.0 game: a folder with the extracted game (Folder...), which holds `exefs/`, the RomFS and any add-on content
     ("Command line" has the layout), or a `.nup` file. Another install folder that Setup built has the same layout
     and works too when its game files are complete, for a second install or another PC;
   - the game language and the install folder.
3. Waits for the setup, one time. The **Build** tab shows each step, its progress and the log. A step ends as Done only
   when it did its work; one that was turned off, does not fit the graphics card or is up to date says Skipped and why
   (`installer/runner.py` `Step.idle`).
4. Plays: **Play** on the finish screen, `xcx.exe` from the install folder, or `XCX-Setup.exe` again, which opens on
   a Play screen while the folder holds a finished build of its release ([command-line.md](command-line.md),
   "XCX-Setup"). The game folder or `.nup` it was built from can be deleted.

On Linux, the **Play** tab has **Create desktop shortcut** and **Add to applications menu**, which each
create a launcher for the installed `xcx` in its game folder. Neither runs automatically. The first uses
the desktop folder reported by `xdg-user-dir` (or an existing `~/Desktop` if the tool is missing). Some desktops
also require you to allow launching the new file. The second uses `$XDG_DATA_HOME/applications` (by default
`~/.local/share/applications`). Setup copies its icon beside the game so it stays available after Setup closes.
Existing files are left alone. If you move the game, remove the old
`xcx-recomp.desktop` entry before creating its replacement.

![The Setup window working through its steps with a progress bar.](images/installer-run.webp)
*Setup running its steps*

The install folder (`main.c` `portable_paths()` reads this layout; it stays portable):

```
<install folder>/
  xcx.exe, SDL3.dll, libopus-0.dll, xcx_xlate.exe
  nvngx_dlss.dll                 NVIDIA DLSS, downloaded by the setup's DLSS step when the player keeps it on
  amd_fidelityfx_loader_vk.dll, amd_fidelityfx_upscaler_vk.dll   AMD FidelityFX (FSR 4 and FSR 3.1) for
                                 upscaler = fsr4 and fsr3, downloaded by the setup's FidelityFX step (Linux:
                                 amd_fidelityfx_upscaler_vk.so, FSR 4 alone, fsr4up-vk built there by that step on an
                                 AMD GPU)
  libffx_fsr3_vk.so              Linux: FSR 3.1 for upscaler = fsr3, copied from the release by the FSR 3.1 step
  licenses/                      AMD-FidelityFX-SDK-license.md, with them; on Linux also fsr4up-vk-LICENSE and
                                 fsr4up-vk-THIRD_PARTY_NOTICES.md
  xcx.ini                       language; the other keys as commented defaults (xcx.ini.example)
  exefs/, romfs/                 extracted from the player's files
  mods/<id>/                     the mods that come with XCX Recomp, a folder each ([mod-folders.md](mod-folders.md)),
                                 beside the player's own
  profile/                       saves; xcx.exe takes the profile/ next to it before the path baked in at
                                 build time, so a moved folder keeps its saves (issue #247)
  player2/                       the second player's settings, saves and log, once one was added (split-screen.md)
  logs/                          xcx.log of the last run, xcx.1.log to xcx.4.log of the runs before it
  shader and pipeline caches     prepared by the setup
  xcx-install.json              what built this folder: release version, input hashes, finished steps
  xcx-install.done              there only while the folder holds a finished build: written when a run finishes,
                                 removed before a run or an update swap changes the folder ("Command line")
  whats-new.json                 the "What's new" data of this version, only when the package carried notes for it;
                                 every setup run rewrites or removes it ("Making a release")
```

## The window's look

The window follows the game's F1 menu: the same colours and font (`runtime/ui/menu_look.h`, Roboto), plates with cut
corners, one bright cursor, and rows of arrow, value, arrow in place of tick boxes. `installer/theme.py` holds the
colours, fonts and shapes, `installer/widgets.py` the controls drawn with them, `installer/gui.py` and
`installer/gui_mods.py` the pages: Setup, Build, Mods and Play. Everything works from the keyboard: arrows, Tab, Enter
and Escape, Page Up and Page Down for the log. On the Mods tab, Enter on a mod goes to its buttons.

**Window Style** in the options picks one of three looks, remembered with the paths in `setup.json`. **F1 Menu**, the
default, is the F1 menu's plain slate. **Xenoblade X** follows the game's own menus: slate header bands, rows without
plates and a glowing cursor whose corners stick out. It is drawn in code, with no picture from the game, and keeps
Roboto, since the game's font can't be shipped. **Glass** has a blue tone over a soft backdrop, which is computed at the
window's size with numpy; without numpy the window takes the F1 menu's look.

`python -m installer.gui --selftest --shots DIR` opens every page in every style, saves a picture of each
(on Windows without needing the window in front; needs Pillow) and fails when a part of a page is missing.

## Updating the port

The player runs a newer installer on the same folder. It reads `xcx-install.json`, keeps `romfs/`, `exefs/`,
`profile/` and `xcx.ini` after checking their hashes, rebuilds `xcx.exe` and re-prepares the shaders. Every
release rebuilds it, since the game carries its version; the same release run again skips what is already done.

The window starts filled in from the last install it ran (issue #155): the install folder and the
game, so an update is one click on Start. A new release unpacks into a new folder, so
the paths live outside it:

- `setup.json` points at the last install folder and keeps the game path of its last Start (`installer/recent.py`). The
  window writes it when Start passes the form's checks. On Windows it is `%APPDATA%\XCX Recomp\setup.json`. On Linux,
  which writes nothing outside the install folder by default, the unpacked tarball keeps it in its own folder
  (`XCX-Setup/setup.json`), the AppImage keeps none (its folder is a read-only mount), and a repository checkout uses
  `$XDG_CONFIG_HOME/xcx-recomp/setup.json` (default `~/.config`). `XCX_SETUP_RECENT=<file>` names the file instead, on
  any system: set it to make the AppImage remember. Under RecompLauncher (`RECOMPLAUNCHER=1` with
  `RECOMPLAUNCHER_DATA` set) it is `setup.json` in the launcher's data folder for the game, on every system, so the
  launcher keeps it with the game.
- The install folder's `xcx-install.json` records `"setup"`, the Setup that last built the game or started it with Play: its folder, or the
  `.AppImage` file. The game takes Clang and `wasm2c` from there to make mods with a `.wasm` ready ([wasm-mods.md](wasm-mods.md)), and Python to make a
  mod's files from the game's own ([mod-builds.md](mod-builds.md)). A
  Setup that was moved is found again once Play in it has started the game.
- The install folder's `xcx-install.json` records `"paths"`, the game the last run named (a run given only `--dest`
  keeps it). The CLI writes them, so a run from RecompLauncher or a script
  counts too, and picking another install folder in the window fills an empty game field from that folder.

The folder's record wins over the per-user file. A path
that moved, is gone or names a kind of file Setup does not take (one an earlier release recorded), or an install folder without `xcx-install.json`, leaves its field empty, and the window waits at
most 1.5 seconds for these checks (a path on a disconnected network share can block). Delete `setup.json` to forget.

A folder an earlier release built from other game files updates the same way: its `romfs/` and `exefs/` are the ones this
release makes, so the extraction's recorded key still matches and nothing asks for the game. Only when those files are
damaged or gone does Setup need the game again, as a folder or a `.nup`.

## Mods

![Setup's Mods page listing library mods and installed mods.](images/installer-mods.webp)
*Setup's Mods page*

Players look after their mods in the game's [Mod Catalog](mod-catalog.md) since 0.3.0. Setup's tab still works and will be
removed in a future release; a notice at its top says so.

The **Mods** tab opens the mod manager for the install folder in the form
(`installer/gui_mods.py` over `installer/mods.py`; `python -m installer.mods --dest DIR ...` is the same from a
console). It lists the mod library, [jmars125/xcx-recomp-mods](https://github.com/jmars125/xcx-recomp-mods), next to
what is in `mods/`:

- The library publishes three lists. `index.json` (format 2) holds only what every released manager can install: Lua
  mods and zips downloaded from their link. `index-3.json` (format 3) also holds those downloaded from their page, in
  parts, or as a RAR. `index-4.json` (format 4) holds every mod, with its catalog page and what it needs from the game;
  Setup and the game read it (up to 64 MB), and the older ones when the library has none. An entry whose `install` number
  is newer than they know is listed as needing a newer version, whatever else it holds. The F1 menu's Credits tab takes its
  authors and mod names from the lists too (`runtime/mod_library.c`, `modlib_authors`). An entry or part with a field of
  the wrong type, or an id another entry already has, is left out.
- Mods hosted in the library come file by file, each checked against the size and SHA-256 in the index: Lua mods, with
  the `mod.json`, texts, pictures and collections of their page, and mods that are a `mod.json` without a script (settings, rules or
  collections). An entry with `"install": 2` may also bring [WebAssembly modules](wasm-mods.md) (`.wasm`, 1 MB each, with a `mod.json`
  in the mod's own folder,
  and no `mod.ini`), `text/<language>.json`, `text/words.json` and `tutorial/<name>.jpg`. A build that reads `index-4.json` but knows only
  way 1 lists it as needing a newer version; the older lists never have it.
  With `"install": 3` the mod's own files come from the library in the same way, and its game files from the zip on its author's page that
  `"zip"` names (`url`, `sha256`, `size`; at most 1 GB). Of that zip an install takes `romfs/`, which it must have, and beside it `minimap/`,
  `mapscreen/`, `collectopedia/`, `variants/` and `art/`; the rest, a script too, is left out (`mod_zip_unpack_game_files` in
  `runtime/mod_zip.c`, `game_files_plan` in `installer/mod_layout.py`). Nothing is placed until both parts are there and checked. Picking that
  zip as a file is refused, with the name of the mod to install from the library.
  Only those file names are accepted (`package_name` in `installer/mods.py`). Lua mods are on when listed in
  `mods/enabled.txt` and apply when the game starts; the others switch like game-file mods.
- A mod that needs a capability the game doesn't have ([mod-state.md](mod-state.md)) shows what it needs, and Install is
  grayed out. Setup knows what the game has once it has started (`mods/capabilities.txt`).
- An install or update replaces the mod's folder whole and puts the old one back when that fails. A folder is deleted only
  when it still holds what an install put there (`content` in its `library.ini`, a SHA-256 over the mod's files). One put
  there by hand, changed since, or of another mod with the same id (an archive you added and a mod of the library's are
  always two) is asked about first, and kept in `mods/.previous/` after a yes; from a console the yes is `--replace`.
  Nothing installs over a mod the build ships: an archive named like one gets a free id.
- Game-file mods are listed by link: the manager downloads the archive from the author's page (GameBanana), checks
  its size and SHA-256, and unpacks its `romfs/` (or `romfs/mod/`) folder into `mods/<id>/romfs/`; `exefs/` is left
  out. **Add archive...** does the same for a zip or RAR the player downloaded. An archive of a script mod (`main.lua`
  beside a `mod.ini`, or the `.lua` or `.wasm` script beside the `mod.json` that names it) is refused with how to add it
  by hand ([lua-mods.md](lua-mods.md), [wasm-mods.md](wasm-mods.md)), also when it brings game files, since its script
  would be left out. A script mod in
  another folder than the game files' (`mod/bdat/` and `extra/main.lua`, or one beside `romfs/`) is left out and named,
  like other files. A copy that an older Setup added as game files has to be removed in Setup first: its record in
  `mods/library.json` would still list the mod as game files. Game-file mods are on when listed in
  `mods/romfs-enabled.txt`, which the game reads again twice a second (`runtime/romfs_mods.c`), so they switch while
  it runs.
- What the game reads from a mod's own folder rather than from its `romfs/` goes to `mods/<id>/` with it, from beside
  the archive's `romfs/` folder (or from the top folder, for an archive without one): the mod's `mod.json`, which
  names its regions, flags, rewards and rows ([mod-state.md](mod-state.md)), its `cheats/` for the Cheats tab (a
  cheat that changes code is built in at the next Setup run, like any cheat file put in `mods/`), its `minimap/`
  tiles for the field minimap and `mapscreen/` tiles for the map screen ([regions.md](regions.md), "The minimap's
  picture"), its `collectopedia/` pictures for its collectibles
  ([collectopedia-pictures.md](collectopedia-pictures.md)), the `card/` pictures and `collections/` the mod catalog shows
  of it ([mod-catalog-cards.md](mod-catalog-cards.md)), its page's `README.md`, `CHANGELOG.md` (each also per
  language: `README.fr.md`) and `pictures/` ([mod-page.md](mod-page.md)), and the `text/` and `tutorial/` of its
  [tutorial](tutorials.md#from-any-mod), with `art/` also those of a feature whose code is part of XCX Recomp ([mod-folders.md](mod-folders.md)). The names match in any case and are installed as the game
  spells them. An archive with two `romfs/` folders has no one folder of the mod, so nothing is taken from beside them.
  The game's Mod Catalog does the same for the zips it installs. Releases up to 0.1.23, Setup and game alike, unpack
  only `romfs/`, so a mod installed with them loses these files; the library's lists do not tell such zips apart. The
  list is `MOD_ROOT` in `installer/mod_layout.py` and in `runtime/mod_zip.h`; a new file the game reads there is one
  entry in each.
- Some sites let people download only from the mod's own page (Nexus Mods). The library lists such a mod with
  `"download": "manual"`, the file's page, its name, size and SHA-256. **Install** then explains that, opens the page
  in the browser on request and asks for the downloaded file; the manager checks it against the library like a
  download of its own and installs it. It never looks through the Downloads folder by itself.
- A mod that comes as several files (a full version and optional pieces, common on Nexus Mods) is one entry with
  `"parts"`: each part has its own file, SHA-256 and size, and `includes` names the parts it already contains. The
  window shows the entry with a row per part. **Install** lists the files, and the player picks all their downloads at
  once; each is matched to its part by SHA-256 (names and order do not matter) and installed as a mod of its own,
  `mods/<entry>.<part>/`, whose `library.ini` adds `group`, `group_name`, `part` and `includes`. Parts switch on and
  off one by one. Setup shows the entry as "N of M parts on", of the parts installed; the Mod Catalog shows one card,
  with a switch for each part.
  A part that contains, or is contained in, one that is on gets an informational line only: the bdat merge takes a
  value that two mods set alike once. Picked files that are no part of the entry are offered to **Add archive**.
- A bdat table as bdat-toolset JSON, `bdat/<file>/<Table>.json` (how the Tweaks mod's options come), is installed
  under the archive's own name and merged into `bdat/<file>.bdat` by the game at start-up. The layout check counts
  such a table as the game's when `bdat/<file>.bdat` is a game file, so a mod of only tables is placed as surely.
- A map mod's pieces, `map/ma9990.pieces/` (`pieces.txt` and the chunk files it names), are installed as they come
  and put together with the game's map by the game at start-up. The layout check counts them as the game's when
  `map/ma9990.wismhd` is a game file, so they are named as map pieces, not as files the game lacks.
- A region mod's paint files, `zone/zone0001/<name>.json` ([region-paint.md](region-paint.md)), are installed as they
  come and painted onto the game's region map by the game at start-up. The layout check counts them as the game's
  when `zone/zone0001.atr` is a game file, so they are named as paint files, not as files the game lacks. A chart
  past the region map, `zone/chart.json` and its paint files `zone/chart/<name>.json`, is counted the same way.
- A zone's placement records as JSON, `gimmick/<zone>/arrangement_<x>/<name>.json`
  ([placement-files.md](placement-files.md)), are installed as they come and combined into the game's
  `gimmick/<zone>/arrangement_<x>.gimk` by the game when the zone loads. The layout check counts them as the game's
  when that placement file is a game file, so they are named as placement records, not as files the game lacks.
- A file patch, `<path>.xpatch` ([file-patches.md](file-patches.md)), is installed as it comes and put on the game's
  own copy of `<path>` when the game opens it. The layout check counts it as the game's when `<path>` is a file of the
  game's archive (`sts.arh`), so a mod of only patches is placed as surely and its patches are named as file patches;
  a patch of any other file (a loose file of the RomFS too), or of a placement file the same package has records
  for, is never used and is named with the files the game lacks.
- `python -m installer.mods --dest DIR install ID --file A --file B` installs a library entry from downloaded files
  from a console, as the window does.
- Archives: zip through Python's `zipfile`, RAR 4 and 5 through `bin/xcx-unpack` (`installer/unpack.c` over the RAR
  readers of libarchive, pinned in `deps/libarchive/`, built by `tools/build_unpack.py` in both release scripts; a
  checkout builds it into `build/unpack/` on first use). 7z is recognized and named, not read. Every entry is checked
  before anything is written: links, devices, password-protected files and paths that leave the folder stop the
  install.
- `tools/check_libarchive_pins.py` checks `deps/libarchive/` against libarchive's own release: it downloads the
  release named in `deps/libarchive/pins.json` (or reads one given with `--archive FILE`), checks the archive's
  SHA-256, then compares every pinned file byte for byte. The mod tests workflow runs it. `--update VERSION --sha256
  HASH` moves to another release: it copies the same files from it and writes `pins.json` again. Take that hash from
  what libarchive publishes for the release (its release page or the signed `.asc`), never from the downloaded file,
  since it is the one value the script trusts; the reviewer compares it with libarchive's. `tools/xz_units.py` does the
  same for the liblzma files in `deps/xz/`, and `tools/libarchive_units.py` lists what the game's own archive reader is
  built from (both libraries).
- An archive with one `mod.json` and no game files (a mod of settings, rules or collections) goes to `mods/<id>/` as it is. Texts and
  pictures beside it are left out. A `mod.json` that names a script, a module that draws or a page stops the install. With anything else beside it the
  game refuses the zip, and Setup reads it as below, which ends in a guess the player confirms.
- Any other archive without a `romfs/` folder is read by `installer/mod_layout.py`: with the install's game files at hand
  (`installer/game_paths.py`: the loose files of `romfs/index.json` and the path hashes of `sts.arh`, XXH64 of
  `/<path>` as the runtime looks them up), it tries each folder of the archive as the top of the game's folders and
  keeps the one under which most files are the game's ("tweaks mod/bdat/common.bdat" becomes `bdat/common.bdat`).
  Without them it takes the first folder that holds `bdat`, `chr`, `sound` or `movie` and says it guessed. Two folders
  that match equally well are two versions of the mod: the window asks which one. The window shows what goes where,
  what is left out (exefs, read-me files, pictures, other folders) and which files the game does not have, and asks
  before installing whenever the archive is not a plain `romfs/` one. `python -m installer.mods --dest DIR add FILE`
  prints the same lines and needs `--yes` (and `--top FOLDER` for a pick) in those cases.
- A game-file mod unpacked into `mods/` by hand, as its download comes, is moved to `mods/<id>/romfs/` the next time
  either manager lists the mods: a folder named after the mod (`Unburger Patch` becomes `unburger-patch`), the Switch SD
  card layout (`atmosphere/contents/0100453019AA8000/romfs`, `contents/<title id>/romfs`, `<title id>/romfs`), a bare
  `romfs/` (those three become `romfs-mod`, `romfs-mod-2` ...) and `romfs/mod/`. It starts off. What sat beside the
  `romfs` folder from `MOD_ROOT` (`mod.json`, `cheats/`, `minimap/`, `mapscreen/`, `collectopedia/` and the rest, in any case) moves
  to `mods/<id>/` first, never over a name already there; when that fails, the `romfs` folder stays where it was (a
  folder named after the mod also keeps its name), the line says so, and the next listing tries again. A mod already in
  `mods/<id>/romfs/` is left as it is, and so is a mod with a `mod.json` alone (data or rules, no game files;
  [mod-logic.md](mod-logic.md)). In both the names must be spelled as the game opens them on Linux; a mod an older
  Setup or game moved keeps its `mod.json` where that left it (`mods/<id>/<folder>/mod.json`): move it up by hand.
  A folder neither manager can use (no `romfs` folder, `mod.json` or `mod.ini`, two `romfs` folders, another game's
  title ID, a Lua or `mod.json` mod with a folder name that is not an id, a zip) gets a line saying why, in the Mod
  Catalog and in Setup's Mods page.
  `installer/mods.py` and `runtime/mod_library.c` both carry these rules (`normalise`); `tests/mods_manager_test.py`
  checks they agree.
- An enabled game-file mod whose `mod.json` requires a capability the build lacks or has off is not loaded; Setup's Mods
  page says so beside the mod in the game's words, from what the game wrote at its last start
  (`mods/capabilities.txt`), or says what the mod needs when that file is missing or older than the game: [mod-state.md](mod-state.md),
  "Mods that need a capability".
- An enabled mod that is all or nothing and doesn't fit the game, is made for another game version, or has a `.wasm` the
  game can't use, shows "On, not applied at the last start" with the game's reason, from `mods/mod-status.txt`:
  [mod-all-or-nothing.md](mod-all-or-nothing.md), [wasm-mods.md](wasm-mods.md).
- Up to 256 game-file mods can be on at once: the first 256 of `mods/romfs-enabled.txt`. One below them stays on the
  list and is not loaded; the log, `mods/mod-status.txt` and its page in the Mod Catalog say so.
- When two game-file mods have the same file, the one higher in `mods/romfs-enabled.txt` wins; a mod turned on goes
  last, and the Mod Catalog's **Load order** tab moves mods up and down. Data tables (`bdat/*.bdat`) are
  merged instead, also a single mod's that lacks something of the game's (`runtime/bdat_merge.c`), table by table and
  row by row against the game's own copy, the higher mod winning where two change the same thing; the rules are in [bdat-merge.md](bdat-merge.md). The
  merged file and a report of every change left out or settled by priority go to `<profile>/bdat-merge/`, and the
  Load order tab shows them; `tests/bdat_merge_test.py` covers the rules. Content mods' region, flag, reward, site and row
  numbers are handed out first, so two of them can sit side by side ([mod-ids.md](mod-ids.md)). A zone's placement
  files (`gimmick/<zone>/arrangement_*.gimk`: where its NPCs, collection points, enemies and location boxes stand) are
  combined label by label the same way, and a mod can ship only its own records there as JSON
  ([placement-files.md](placement-files.md)).
- A mod that changes the world map ships only the pieces it changed, in `romfs/map/ma9990.pieces/`; the game puts the
  map together from its own files and every enabled mod's pieces, the higher mod winning where two change the same
  entry: [map-mods.md](map-mods.md). The map is put together once per start, so turning such a mod on or off applies
  at the next start.

Saves are never touched. The game uses a game-file mod's copy the next time it loads the file, so data read at
start-up (the bdat tables, map pieces) needs a restart.

Game-file mods keep their own flags and survey reward marks in a file next to each save slot, never in the game's save:
[mod-state.md](mod-state.md). A game-file mod can also add map regions of its own, with hexagons, a survey rate, rewards
and rows in the survey panels: [regions.md](regions.md), and one made step by step in
[making-a-region-mod.md](making-a-region-mod.md). A file of the game's archive that a mod changes only a little can
ship as a patch of the game's copy instead of the whole file: [file-patches.md](file-patches.md).

The game has the same manager in its [Mod Catalog](mod-catalog.md) (`runtime/mod_library.c`: WinHTTP downloads on Windows,
curl on Linux, `runtime/mod_zip.c` unpacks), with the same checks and folder layout, `MOD_ROOT` included, except
that it reads every name as UTF-8 and refuses one that is not (Setup reads a name without the zip's UTF-8 flag as
CP437), refuses a path of 1024 bytes or more than 128 parts, refuses game files whose `mod.json` names a script, a drawing or a
page that the zip doesn't have, and compares case in ASCII only. Both write
`mods/<id>/library.ini` (name, author, version, kind; a part also group and group_name), so each sees the other's
installs and updates. Both also read a mod's own descriptions there (`description`,
`description.zh-Hans`), and neither removes a mod that comes with XCX Recomp. Setup knows those by the folders it
carries and the ones its install record names (`steps.mods.folders` in `xcx-install.json`), as long as the folder says
`builtin = 1`, and by `mods/builtin-mods.txt`, where the game lists the ones still built into it
([builtin-mods.md](builtin-mods.md)); a copy under another id is an ordinary mod. An archive named like one of ours gets
a free id (`target-lines-2`). The game's list holds 512 mods; past that, the catalog says how many are not listed.

An install or update in the game happens whole or not at all, also when the game ends in the middle:

- The new files are written to `mods/.install-<id>/` and checked there. Then the mod's folder is renamed aside and the
  new one renamed into its place. When the game ended in between, its next start puts a missing
  folder back and corrects the lists of the mods that are on (`modlib_put_back`). What was left over is deleted when
  the library is first read after that, for example when F1 > Mods is opened.
- A file another program is reading, such as a virus scanner, holds up a rename; the install waits up to a second for it.
- `library.ini` records what an install put there: `content`, a SHA-256 over the mod's files. A folder that still
  matches is replaced without a question. The catalog asks before it replaces one that was put there by hand, was changed
  since, belongs to another mod with the same id, or has no such record because an older version installed it. After a yes,
  the old folder is kept in `mods/.previous/`, which nothing deletes.
- The new version of a mod that runs waits in `mods/.queue/` and takes its place at the next start of the game, before anything reads
  the mods (`mod_journal.c`). Mods installed together change together or not at all. A start checks a waiting version against its
  `content` first, and leaves it out when it is damaged or when the copy it was for was changed or replaced meanwhile.
- The version an update replaces is kept in `mods/.versions/`, one for each mod and 2 GB in all, so a mod can go back to it.
- **Remove** turns the mod off, renames its folder and deletes it, also one that was changed by hand; none is kept. When the
  game ends before the rename, the mod can still be there, turned off, or with only its script on.
  When a list can't be written or the folder can't be renamed, the mod stays on as it was.

Setup's look is described in "The window's look" above.

## Setup steps

1. **Check** before writing anything: the game is a folder or a `.nup`, its code is the 2.0.0 update's (by
   hash, `tools/game_check.py`), enough space is free on the target disk (about 21 GiB for a
   first install, 18 GiB after it), the CPU has at least x86-64-v2 (SSE4.2, POPCNT), a Vulkan 1.3 GPU exists. Each
   failure is one clear message. Without AVX2 (x86-64-v3) there is a warning instead: the game is then built for
   x86-64-v2 and runs slower. When any step below is going to change the install folder and that folder's game runs,
   the run stops first with "close the game" (`steps.py`, `Check.game_closed`), on Linux too, where nothing locks a
   running exe; a run with nothing to change goes on. A first install needs an empty folder, or one that holds only
   `mods/`, `logs/` and `profile/` (`Check.dest_ready`): RecompLauncher's folder buttons can make them before the setup
   has run, and what is in them stays.
2. **Extract**: put the game's ExeFS and RomFS into the install folder and verify the hashes.
3. **Lift** the ExeFS to C (`recomp/gen.py`, `recomp/patches-upd.txt`) into a temp folder next
   to the installer.
4. **Compile** the generated C, `modules.c`, `romfs.c`, `patches.c` and `mod_menu_adapter.c` (they bake the per-install layout, RomFS
   hashes, patch page and mod menu capabilities) and link
   them with the prebuilt runtime library into `xcx.exe` (`build_game.py --runtime-lib`; about 3 min on 24 cores).
5. **Mods**: the folders of the mods that come with XCX Recomp go into `mods/` (`installer/mod_folders.py`;
   [mod-folders.md](mod-folders.md)). The game holds only their code and never puts a folder back. The step runs again
   whenever a file of one is missing or differs, so running the same Setup repairs a deleted or damaged folder. A
   folder is replaced whole: the new one is written beside it and renamed in, and files the new version doesn't have go
   with the old one. The rest of `mods/` is never touched. Another mod under one of our ids (no `builtin = 1` in its
   `library.ini`), a link of that name included, stays, with a warning; the swap of a staged
   update leaves it alone too, with only a line on its error output. `mods/` itself may be a link to another disk. A
   folder that can't be written is a warning too: the game works with an older folder or none, and the next run tries
   again. Setup turns none of them on or off; the game applies `library.ini`'s `default` the first time it sees one.
   `xcx-install.json` records a SHA-256 of each folder.
6. **Prepare** the shaders in the install folder. The translator goes next to `xcx.exe`; then one of the window's
   three choices (`--prepare-shaders now|background|off`):
   - **now** (the default, in the window and on the command line, launchers included): `tools/prepare_shaders.py`
     writes the seed (every shader of the game's data archive and of the add-on content, about 15 s) and
     `xcx.exe --prepare-shaders` translates it and builds it into the GPU driver's cache (about a minute on a recent
     desktop, a few minutes on an older laptop; the window shows the time left). A rerun with the list already there
     only refills the driver's cache (`xcx.exe --warm-shaders`, seconds);
   - **background**: only the seed; the game prepares it at its next start while it runs and shows its progress in a corner (`shader_prepare` in `xcx.ini`, default 1; the threads it
     uses are `shader_prepare_threads`, 1 to 16, default an eighth of the CPU threads, 1 to 4; both apply at the next
     start);
   - **off**: no seed (an earlier one is removed); the game translates each shader when it first meets it.

   A new seed or another translator deletes `shader-prepared.bin` and `shader-prepared.id`, and the game also
   prepares again when the id names another translator or graphics card; a failure only warns. A translator rebuilt
   from the same sources (every release) is the same translator: the setup compares the identity in `xcx_xlate.id`,
   not the exe's bytes, so an update keeps the cache. Variants that fail to translate are left out of the list and
   translated in play when met. In the game, Advanced
   → Shaders and pipelines has **Prepare shaders now** (the background pass at once) and **Clear shader cache**
   (deletes the caches at the next start, or at the setup's next run with "now", which then prepares into them; the
   seed stays, and from a folder `XCX_SHADER_CACHE` names only the cache's own files go). The window keeps the choice
   a folder was set up with when that folder is chosen again. A prepared list whose translations are no longer in the
   shader cache's `in/` folder is removed so the shaders are prepared again: by the setup when half or more are gone,
   and by the game at its start when half or more of up to 64 records sampled across the list are gone. The box
   "Rebuild" beside the choice (`--prepare-again`; greyed out until the install folder has shaders, and with off)
   deletes the shader cache and the list on purpose first: the whole default `shader-cache` folder, or only the
   cache's own files from a folder `xcx.ini` names (never the install folder or one above it). The seed and the
   prepared list live beside `xcx.exe`; the setup finds the cache folder as the game does, from `shader_cache` in
   `xcx.ini` or `XCX_SHADER_CACHE` in the environment (which wins, as in the game), or `shader-cache` beside
   `xcx.exe`. A relative folder is taken from the folder of `xcx.exe`, in the game too, so a game started from another
   folder uses the same cache. Rebuild while the game runs
   stops at Check with "close the game" (1.); a read-only folder says so instead.
7. **DLSS** (the window's NVIDIA DLSS row, on by default, or `--dlss`; Windows with an NVIDIA RTX GPU): download
   `nvngx_dlss.dll` from NVIDIA's own DLSS SDK repository (github.com/NVIDIA/DLSS, a pinned tag, NVIDIA RTX SDK
   license) into the install folder and check its size and SHA-256 (`steps.py`, `Dlss`). The release does not ship
   the library; NGX loads it from the folder of xcx.exe for `upscaler = dlss`. A DLSS library already in the folder (a
   newer one the player put there) is kept. Without an RTX GPU the step only logs and does nothing; a failed download
   warns, the game runs without DLSS, and the next run of the setup tries again.
8. **FidelityFX** (the window's AMD row, on by default, or `--fsr4`; `steps.py`, `Ffx`): the library the game loads
   for `upscaler = fsr4`, and on Windows for `fsr3` too, into the install folder. The step fetches AMD's files as the
   DLSS step fetches NVIDIA's. On Windows (row "AMD FSR 4 and FSR 3") it runs on every GPU: the same DLL holds
   FSR 4, for AMD GPUs, and FSR 3.1, for most. On Linux (row "AMD FSR 4") the library
   holds FSR 4 alone, so the step runs only when the game would run on an AMD GPU: one of the Vulkan devices the check
   found has "AMD" or "Radeon" in its name, an integrated one counting only on a PC without a discrete GPU (which of
   them FSR 4 runs on, the game learns from the library). Otherwise it writes one log line and does nothing, and checks
   again on every setup run, so a GPU added later gets it. `--fsr4-any-gpu` (command line only) runs it on any GPU
   there, to test the game with the library on a GPU without FSR 4; on Windows it does what `--fsr4` does.
   - Windows: download AMD's signed `amd_fidelityfx_loader_vk.dll` and `amd_fidelityfx_upscaler_vk.dll` from the
     FidelityFX SDK repository at tag v2.4.0 (`Kits/FidelityFX/signedbin`, about 36 MB) and check each one's size
     and SHA-256; one already there with the pinned hash is not downloaded again.
   - Linux: AMD ships no Linux library, so the step builds one: fsr4up-vk's `amd_fidelityfx_upscaler_vk.so`, an
     implementation of the same API that carries AMD's FSR 4 shaders and network data. fsr4up-vk's source is in the
     release (`third_party/fsr4up-vk`, unmodified at a pinned commit; the build checks one SHA-256 over its files). The
     step downloads AMD's upscaler DLL (as on Windows, checked by size and SHA-256), reads it as data with fsr4up-vk's
     `tools/setup.py` (the setup's own Python, `-I`: nothing in the DLL runs) and compiles the library with the setup's
     clang against its sniper sysroot (`installer/fsr4up.py`). On a Ryzen 5 7600X the build takes about 10 s, plus the
     download (about 36 MB), and needs about 200 MB of temporary space. A release uses nothing from the system for it; a dev layout on Linux (a repository)
     builds with the system's clang, against `/` as the sysroot and `/usr/include`'s Vulkan headers.
   The SDK's licence (both DLLs are under its MIT terms), downloaded first unless the pinned copy is already there, goes to the folder's `licenses/` as
   `AMD-FidelityFX-SDK-license.md`; on Linux fsr4up-vk's `LICENSE` and `THIRD_PARTY_NOTICES.md` (its notices for the
   AMD code and data it carries) go there as `fsr4up-vk-LICENSE` and `fsr4up-vk-THIRD_PARTY_NOTICES.md`, and the build
   does not start when the source lacks them. The libraries are put in place last, so a failed download or build leaves
   the old ones. A library in the folder that is neither the pinned one nor what the last run installed is the player's:
   it is kept, with a warning, and the other DLL is still fetched. A failed download or build warns: the game runs
   without the library (the upscaler setting keeps the game's FXAA and the log says why), and the next run of the setup
   tries again. The step's key is the option and the pins, so a release with new ones fetches again; a library
   deleted from the folder comes back on the next run. To remove the libraries, turn the row off (or leave out `--fsr4`)
   and run the setup, then delete them (`amd_fidelityfx_*` in the install folder): with the step off, the setup leaves
   them where they are and fetches nothing. An install made by RecompLauncher cannot do this: the launcher always
   passes `--fsr4`, so deleted libraries come back at the next setup run it starts (on Linux only with an
   AMD GPU).
9. **FSR 3.1** (Linux only; `steps.py`, `Fsr3`): copy the release's `libffx_fsr3_vk.so` (about 1 MB), which the game loads
   for `upscaler = fsr3`, beside the game and AMD's licence into `licenses/`. No option, no download, on every GPU. As in
   step 8, a library there that neither this release nor the last run put there is the player's and is kept, with a
   warning, and a failed copy warns and is tried again on the next run. A deleted library comes back. Windows has no
   such step (step 8's DLLs hold FSR 3.1), and a repository has no library to copy.
10. **Clean up** the temp folder (generated C and objects, about 1.3 GB). Every run also writes the language into
   `xcx.ini` and leaves one line each of `lang`, `fps_limit` and `upscaler` there, with the value of the last one: the
   game uses the last line, RecompLauncher edits the first (`installer/ini.py`).

A canceled or failed setup resumes from the last finished step (`xcx-install.json`).

## Updating from the game

The game can update itself ([in-game-updates.md](in-game-updates.md)): it downloads the newer release into
`<game>/update/setup-<version>/` (unpacked on Windows, the AppImage on Linux) and, after it quits, runs that release's
CLI on its own folder (`installer/update.py`).
The player's game files are not needed while the new release expects the same ones (the extraction's key is
unchanged); when it does need them, the helper stops in the check, before any step changes the folder, and the player
runs Setup by hand. RecompLauncher updates its games itself, so under it (`RECOMPLAUNCHER` set) every one of these
options refuses, with exit code 2, and writes nothing.

```
python -m installer --apply-update --dest GAME [--wait-pid PID] [--relaunch] [--progress-lines]
python -m installer --stage DIR --dest GAME [--watch-pid PID] [--jobs N] [--progress-lines]
python -m installer --apply-staged DIR --dest GAME [--wait-pid PID] [--relaunch]
python -m installer --rollback --dest GAME [--wait-pid PID] [--relaunch]
```

- `--apply-update`, `--apply-staged` and `--rollback` first wait for the game: for `--wait-pid` to end (up to ten
  minutes), then for the folder's exe to be released (up to a minute more). Every check comes after that wait, so even a
  quick refusal never relaunches the game while the old one is still closing. Then they copy `profile/` to
  `update/save-backups/<old version>-<UTC stamp>/`, keeping the newest three; a rerun of the same release on a profile
  with the same contents makes no new one.
- `--apply-update`: the update in place. Runs the steps as an update with the options the folder's last run used (DLSS,
  FSR 4, the shader choice; the language from `xcx.ini`). Once it succeeds, a build kept by an earlier
  `--apply-staged` is dropped, and so is `update/staged` when it was staged for this folder: both were made from the
  build it replaced.
- `--stage DIR`: builds the release into `DIR` while the game may still run, at the lowest scheduling priority. `DIR`
  is on the install disk, outside the install's inputs and the helper's own folders; `GAME/update/staged` is the usual
  place. It links to the install's `romfs/`, `exefs/`, `aoc/`, `mods/` and `profile/` (junctions on Windows, symlinks
  elsewhere) instead of copying them; the build bakes their real paths into the exe. It starts from copies of
  `xcx-install.json`, `xcx.ini` and the downloaded DLSS and FidelityFX libraries, so nothing is fetched again, and
  prepares the shaders as "background" (the game translates them at its next start; the player's own choice is kept in
  `xcx-stage.json` and goes back into the record at the swap). Nothing outside `GAME/update/` changes (an empty
  `profile/` is made when there is none, for its path). A disk without folder links (FAT32, exFAT) is refused before
  anything is made (`update.stage_no_links`); `--apply-update` still works there. A staging run that stopped resumes
  where it stopped, and one whose preparation was cut short starts over. `xcx-stage.json` in `DIR` names the install,
  the release it was staged from and, once the build finished, the release it holds. A staging run stops, as canceled
  (exit 5) and ready to resume, when `GAME/update/stage.stop` appears (the game writes it when the player loads a save)
  or, with `--watch-pid`, when that process ends: it ends the tools it runs at once (so their memory goes back) and
  leaves the stop file for the game to remove. On Linux the tools are ended by session, compiles included, and each
  tool's session gets the lowest autogroup weight as well as nice 19. `--jobs N` caps the lift's and the compile's
  parallel jobs below each tool's own choice by cores and memory (`gen.py` and `build_game.py --max-jobs`; the game
  passes a quarter of the processor's threads while the player plays). A staging run sizes the lift and the compile by
  the physical memory free as each starts (`gen.py` and `build_game.py --free-memory`), since the game holds part of
  it; other runs size the lift by the memory the system can still commit and the compile by the installed RAM.
- `--apply-staged DIR`: swaps the staged build in by renames, a matter of seconds. Each top-level entry the staged
  build made (`xcx.exe`, its DLLs, `romfs-index.bin`, the translator, the shader seed, `licenses/`, `build-cache/`,
  `xcx-install.json` last, ...) replaces `GAME`'s; the replaced ones go to `update/previous/`, whose `manifest.json`
  lists the names. `xcx.ini`, the inputs and everything the player made stay; `xcx.ini`'s language is the one it holds
  at the swap. When the staging did not finish, was staged from another build than the one in place, read other game
  files than the install holds now (the extraction's or add-on content's key differs), or sits on another disk, the
  release is installed in place instead, as `--apply-update` does: the game asked for it as it closed.
- `mods/` is the player's and is never swapped. The folders of the mods that come with XCX Recomp go with the build one
  by one: a staging run writes the new ones to `DIR/mod-folders/` (its `mods/` is the running game's), the swap copies
  the ones in place to `update/previous/mods/` before it puts the new ones in, and `manifest.json` notes which there
  were (`mods`). `--rollback` brings back what was there, the player's edits included, and takes away a folder that build
  didn't have. They are copied, not renamed, since `mods/` may be a link to another disk. A folder that can't be written
  then stays as it is; the build works with it, and the next Setup run repairs it.
- `--rollback`: swaps `update/previous/` back in the same way; the build it replaces becomes `update/previous/`, so a
  second rollback undoes the first. One build back only, and refused when that build was made for other game files
  (`update.previous_stale`), or was not kept by the swap that brought in the build now in place.
- `xcx-install.done` does not move with the build. A swap removes it before its first rename, and writes it again as
  the folder's record says once the renames are done or undone.
- A swap writes each rename to `update/swap.json` before it makes it. A rename that fails, or a cancel, puts back the
  ones done before it at once (every one is tried). A swap cut short by a crash or power loss is undone by the next run
  of an action that waits for the game, or finished when only storing `previous/` was left; `--stage` refuses until
  then (`update.swap_pending`). When the install's record changed since (the swap got as far as the new record, or
  Setup rebuilt the folder by hand), the journal is dropped instead, since the folder holds a whole build.
- Each run writes `GAME/update/result.json`: `ok`, `action`, `from` and `to` (releases), `error` (a message id of
  `installer/text/en.json`, empty on success), `params` (the message's parameters, when it has any), `intact` (the
  build that was there is still in place), `exit`, `finished`. Builds also write the launcher's progress lines
  (`--progress-lines`' format, without `wrong-input`) to `GAME/update/progress.txt`; stdout carries the usual events. `--relaunch` starts the
  game, detached, after a success and after a failure that left the old build intact, never after a refusal or a
  cancel that came while it waited for the game.
- One helper runs per install at a time: `update/helper.lock` is locked by the operating system for the helper's life
  (the lock goes with the process, also when it is killed), and a second helper exits 2 without writing a result. The
  actions that wait for the game first wait for the lock while the `--wait-pid` process still runs (up to ten minutes)
  and a minute after, so the helper the game starts as it quits goes on once its own background build has stopped,
  also one that stops only with the game. On a file system without such locks the helper runs unlocked,
  with a warning.
  `--stage` takes neither `--wait-pid` nor `--relaunch`, and only `--stage` takes `--watch-pid` and `--jobs`; under
  `--play` `--wait-pid` and `--relaunch` still go to the game. None of the four
  takes `--lang`, `--prepare-shaders` or `--dlss-file`: an update keeps the folder's own choices.
- Exit codes: 0 done, 2 refused (RecompLauncher, the game still running, another helper running, a swap to undo
  first), 3 needs the game files (run Setup by hand), 4 failed (see `intact`), 5 canceled.

## Command line

`installer/` (stdlib only; `installer/layout.py` maps the release folder and, in a repository, the dev toolchain):

```
python -m installer --game PATH --lang CODE --dest DIR [--root DIR] [--temp DIR] [--verify]
                    [--play [GAME ARGUMENTS...]]
```

- On a folder with `xcx-install.json` only `--dest` is needed; the game only when the extraction must run again. A `--game` that
  Setup cannot use is an error only then, so an old shortcut or launcher entry still updates the folder.
- `--game PATH` (or `--base PATH`, the same) is a folder with the extracted game or a `.nup` (`installer/game_files.py`).
  `--update`, `--dlc` and `--keys` of earlier releases are accepted and ignored.
- For a launcher or a script (RecompLauncher passes them, `recomplauncher.json`): `--lang auto` keeps the language already in `xcx.ini`;
  `--dlss-file PATH` copies a DLSS library, only NVIDIA's release the download takes (`DLSS_SHA256`), instead of
  downloading one; `--fsr4` runs the FidelityFX step (step 8) as the window's row does, on by default there;
  `--progress-lines` prints `progress 0.4 Text` lines instead of JSON events. When the folder or `.nup` given is the
  wrong one (another game, another version, damaged), it also prints `wrong-input base <reason>` before it fails:
  RecompLauncher then shows the reason beside the file and asks for another
  (`WRONG_GAME` in `installer/events.py` lists the errors). A file or folder that Setup may not read, or that is gone,
  gets no such line, since the player may have picked the right one. The output is UTF-8. Empty values
  (`--base=`, a launcher's input left empty) count as not given.
- `recomplauncher.json` lists `xcx-install.done` as `prepare.done`, so RecompLauncher takes a folder without it as not
  built. `xcx-install.json` cannot say that by its presence: it is saved after every step. `prepare.keeps_copy` and
  `folders.game` let the launcher update a build without the player's copy: it then leaves out every argument that names
  the copy, so the copy stays one argument (`--base={input:base}`).
- `--play` (`installer/play.py`): once the folder holds a finished build of this release, start the game and wait for
  it; the exit code is then the game's. A folder that already holds one, given no game files, starts at once without
  running the steps. With `--play`, arguments the installer does not know and all after a lone `--` go to the game
  (`--fullscreen`, `--set KEY=VALUE`, [command-line.md](command-line.md)); without it they are a usage error.
- An extracted game (`installer/extracted.py`): a folder holding `exefs/` of the 2.0.0 update and the updated game's RomFS
  as an image (`romfs.bin` or `romfs/romfs.bin`, hard-linked into the install when it can be) or as loose files
  (`romfs/`). Add-on content is optional, as loose files in `aoc/<index>/`. An install folder has this layout, so one can
  be the game of another; its packed image is accepted by the hash in its own `index.json`. The
  ExeFS and an image are checked by their hashes. Loose files are checked one by one against
  `tools/data/romfs-files-xcx-<version>.json` (the SHA-256 of each path, size and SHA-256 of each file, written from a
  verified extraction by `tools/romfs_files.py`) and packed into a new `romfs.bin`: `xcx.exe` reads the RomFS only at the
  offsets of its index, so the image need not be the cartridge's byte for byte.
- A `.nup` (`installer/nup.py`): recognized by its
  contents. One file with the base game, its update and its add-on content. It is read in place as an extracted game: the ExeFS of
  its newest update is written to the temp folder and checked by hash, the base game's RomFS files with the updates'
  laid over them go through the loose-file check and packing, and each add-on content's RomFS goes to `aoc/<index>/`.
- stdout: one JSON event per line, types `start`, `plan`, `step` (started, done, skipped), `progress` (step, phase,
  done/total/unit), `space` (bytes needed and free on the install disk and the temp disk), `warning`, `error`, `end` (`installer/events.py`). Messages are ids with parameters;
  `installer/text/en.json` holds their English text. The human-readable log goes to `<temp>/logs/`.
- Exit codes: 0 done, 1 failed, 2 bad command line, 3 canceled (the update options have their own, "Updating from
  the game"). The window cancels with Ctrl+Break to the installer's process group.
- Each step records a key over its inputs (runner.py). A step with the recorded key and intact output is skipped, so
  resume and update are one rule; output kept from another release is re-hashed first.
- Space: the check asks for the merged RomFS (13.3 GiB), 4 GiB for the caches and the exe beside it, and 3 GiB in the
  temp folder.
- Window (`python -m installer.gui`, `installer/gui.py` draws, `installer/guilogic.py` decides): form, step list with
  progress, space line, live log, Cancel (Ctrl+Break to the CLI's process group, then it waits for the exit),
  the result on the same Build tab with Open folder and Play; the Play tab first when Setup finds a finished build of its release
  (`installer/play.py`, [command-line.md](command-line.md)). The window is in
  English; every sentence is an id in `installer/text/en.json`. A folder with `xcx-install.json` needs only the
  folder. The game goes to the CLI as `--game`; a folder that is no extracted game (`Form.extracted_game`) and a
  file that is no `.nup` (`Form.nup_game`) are refused in the form.
  `--selftest [--shots DIR]` builds every screen in every style and closes itself. `--mods-index FILE|URL` gives
  the Mods page another library index (format 2, 3 or 4; an `https://` link or a file), to try entries before they are
  published; the window says so in the warning color while one is in use.
- `tests/installer_gui_test.py`: event model, form, catalogs, cancel, the self-closing window and one end-to-end run
  of the CLI in `--verify` mode (needs `build/install-test` and `build/extracted/upd`; see its docstring).
- `tests/installer_play_test.py`: the finished-build marker, where Setup looks for one, the arguments the game gets and
  a fake game started from the window's and the CLI's `--play`.
- `tests/installer_test.py`: bookkeeping with fake steps. `tests/installer_e2e.py`: a dev-mode run with the files of
  `config.local.toml`.
- `tests/installer_update_test.py`: updating from the game ("Updating from the game"), every option with fake steps,
  and the swap's failure paths.

## Release layout

The unpacked release; `tools/make_release.py` assembles it and `--zip` packs it:

```
XCX-Setup.exe        starts python/pythonw.exe -m installer.gui (installer/launcher/launcher.c, no console)
installer/            the installer: steps, CLI, window, text catalog; release-files.txt lists the package's files
python/               Python 3.14.9 embeddable + numpy, lz4 (+ tkinter for the window)
recomp/, tools/       the lifter and the build, check and shader scripts the steps run (copied from the repo)
llvm/                 llvm-mingw, x86_64-only subset (Apache-2.0 with LLVM exception; mingw-w64 parts permissive)
mods/                 the folders of our mods as the setup installs them, from tools/data/builtin-mods
runtime/              libxcxrt.a, libxcxrt-v2.a (CPUs without AVX2) and the headers the generated code and
                      modules.c/romfs.c/patches.c include
bin/                  xcx_xlate.exe, SDL3.dll, libopus-0.dll, ninja.exe, xcx-unpack.exe (RAR mods),
                      wasm2c.exe (the game runs it to make mods with a .wasm ready, wasm-mods.md)
data/                 expected hashes; no shader list (XCX's seed is the census, tools/shader_census.py)
THIRD_PARTY_NOTICES.md
xcx.ini.example, VERSION  the default ini; the release string (the repository's VERSION plus the commit)
release-notes.json   the "What's new" data, only in a package built from the version's own tag: v<VERSION>, or a candidate's test-<VERSION> ("Making a release")
```

- `installer/release-files.txt` holds the size of every file in the folders the steps use (`installer/whole.py`). Check stops when one is
  missing or has another size: an unpack that ended early or went over an older release's folder. To try a changed file
  in an unpacked release, delete the list.
- SDL3 comes from the upstream release, not MSYS2: MSYS2's DLL imports the LGPL libiconv.
- Every bundled third-party piece gets a row in `THIRD_PARTY_NOTICES.md`.
- The release contains nothing game-derived but the execution profile `tools/data/pgo/pgo-upd.profdata.xz` (run counts
  of the lifted functions, named by guest address; docs/building.md, "Profile-guided build"). `make_release.py` runs
  `tools/check_content.py` over the folder before it finishes, and that check lets the profile through only as an xz
  stream holding an LLVM indexed profile.
- On Windows the Compile step builds the game with that profile at -O2 (`installer/layout.py` pgo); Linux has none,
  since the profile belongs to the LLVM of the Windows toolchain.

## Linux release

`tools/make_release_linux.py` builds the same setup for Linux and packs it as `XCX-Setup-<version>-linux.AppImage` (the static
type-2 runtime: no libfuse2 needed on the host) and as `XCX-Setup-<version>-linux.tar.gz`, the same folder unpacked
under `XCX-Setup/` with the start script `xcx-setup`, for a launcher that deploys it where an AppImage cannot run
(a Flatpak sandbox has no FUSE). The player makes the AppImage executable and starts it; on a Steam Deck, from
Desktop Mode. Building the release also needs Git, `make`, `pkg-config`, `file` (used by appimagetool) and
`glslangValidator` (`glslang`; `glslang-tools` on Debian and Ubuntu; `spirv-val` checks the shaders when present).
Use Xvfb for the installer selftests on a headless machine. The bundled Tcl/Tk 9.0.4 is rebuilt with
Xft against the sniper sysroot so the window can use TrueType fonts. The setup builds the game into the folder they pick, as on Windows, and the game is `xcx` there with
`libSDL3.so.0` beside it. The folder inside the AppImage:

```
AppRun                starts python/bin/python3 -m installer.gui (no bytecode written into the read-only mount)
xcx-setup             the tarball's start script: AppRun with the same arguments
xcx-setup.desktop, xcx-setup.png
installer/, recomp/, tools/, data/, mods/, licenses/, THIRD_PARTY_NOTICES.md, xcx.ini.example, VERSION   as on Windows
third_party/fsr4up-vk/   fsr4up-vk's source, which the FidelityFX step builds (Linux only)
python/               python-build-standalone 3.14 (with tkinter) + the installer's packages; a .pth puts the folder,
                      tools/ and recomp/ on sys.path
llvm/                 LLVM 23 (clang, lld, llvm-ar) and llvm/sysroot: the files of the Steam Runtime 3 "sniper" SDK the
                      game's compile and link read, and libstdc++'s headers (815 files, 12.6 MB) for the FidelityFX
                      step's C++ build of fsr4up-vk
runtime/              libxcxrt.a, libxcxrt-v2.a, headers, the install-side sources, xcx.png; deps/ with
                      the Vulkan headers, VMA and a static zstd
bin/                  xcx_xlate, ninja, libSDL3.so.0, xcx-unpack (RAR mods), wasm2c (mods with a .wasm), libffx_fsr3_vk.so (FSR 3.1, built
                      from AMD's open source by tools/fsr3lib/build.py; CI runs tests/fsr3_lib_check.c on it)
```

- What we compile is built against the sniper sysroot (glibc 2.31): the game, hostcheck and the translator
  need no newer glibc. The game links Opus, libvpx, zstd and libstdc++ statically and needs only glibc, the system's
  Vulkan loader and the SDL3 beside it. The setup itself needs glibc 2.34 (Ubuntu 22.04, Debian 12, Fedora 35,
  SteamOS 3): the official LLVM binaries are built against it. `make_release_linux.py`
  checks every ELF file in the folder against that floor (`check_glibc`), and the setup's check step stops with one
  message on an older system.
- The setup's temp folder is `.setup-temp` inside the install folder (`--temp` changes it): the AppImage is mounted
  read-only, and a Steam Deck's `/home` is often too full for the generated C while the game goes to the SD card.
- The game keeps Mesa's shader cache in `mesa-cache` beside `xcx` unless `MESA_SHADER_CACHE_DIR` is set, for the
  same reason: RADV fills its default folder in `~/.cache` up to 1 GB. With NVIDIA's driver loaded, its cache goes to
  `nvidia-cache` beside `xcx` unless `__GL_SHADER_DISK_CACHE_PATH` is set (`runtime/vk_device.c`).
- Nothing else goes outside the install folder: the setup's tools get `TMPDIR` in the temp folder
  (`installer/cli.py`), the game's settings, saves, logs, mods and caches live beside `xcx`, and the AppImage
  remembers no install folder unless `XCX_SETUP_RECENT` names a file for it (`installer/recent.py`). The one exception is the system's own font cache: the setup
  window's Tk asks fontconfig for fonts, and fontconfig may refresh `~/.cache/fontconfig` as it would for any program. The game itself writes
  one file elsewhere, and only once a mod made of WebAssembly is on: its key, `~/.local/share/xcx-recomp/script-mods.key` ([wasm-mods.md](wasm-mods.md)).
- The window cancels through SIGTERM to the CLI's process group (the CLI handles
  it as Ctrl+Break on Windows) and opens the finished folder with `xdg-open`.
- Requirements beyond Windows': Linux 6.7 or later (the write watch, `docs/building.md`) and glibc 2.34.
- On Linux, a Steam Deck included, play this build, not the Windows release through Proton. On a Steam Deck OLED
  (2026-11-27, commit 2fafc91, the Deck's device profile, no mods) the Windows build never reached the game world:
  4 of 4 boots with Proton 10.0 ended in a Vulkan device fault, and 4 of 4 with Proton 11.0 in a crash in the game
  code, all within 40 s. The Linux build of the same commit reached the world in 47 of 47 boots.
- On a Steam Deck, [steam-deck.md](steam-deck.md) has the recommended settings and what they were measured with.

## Making a release

`.github/workflows/release.yml` builds both packages with no game files. `libxcxrt.a` takes `MOD_COUNT` and
`MOD_MAIN_BASE`, all the runtime reads of the module layout, from `tools/runtime-layout/layout.h`; nothing game-derived
reaches a runner or a package except the committed execution profile, which also builds the Windows `libxcxrt.a`.

Each run builds `XCX-Setup-<version>-windows.zip` on Windows and `XCX-Setup-<version>-linux.AppImage` and
`XCX-Setup-<version>-linux.tar.gz` on Linux, with
`check_content`, the check-only installer pass and the window's `--selftest` inside `tools/make_release.py` and
`tools/make_release_linux.py`. Runners have no GPU, so the host check runs on Mesa's CPU Vulkan driver
(`.github/actions/software-vulkan`). A second runner then unpacks each package and repeats those checks
(`tools/check_release.py`), and on Linux also starts a fake build with `--play` through `AppRun` and `xcx-setup`. Downloads are kept in `toolchain/release-dl/`, each checked against its pin. A release run restores the PR checks' download cache from `master` (`tools/ci_cache_keys.py`) and saves none; everything in the packages is unpacked and built from those checked downloads in the run. In a local run and in the PR checks, the Linux `xcx_xlate` and Tcl/Tk builds in `toolchain/release-work/` are reused while their sources, the LLVM and the sysroot are unchanged (each tree's `.built` stamp); delete a tree to build it again.

For a test build, push a tag `test-<name>` on the commit to try (`git tag test-issue123 && git push origin
test-issue123`), or start the Release workflow on a branch from the Actions tab (`gh workflow run release.yml --ref
<branch>`). Either only builds and checks: no draft release is made. The packages are the run's artifacts, named
`XCX-Setup-test-<name>-windows.zip`, `XCX-Setup-test-<name>-linux.AppImage` and `-linux.tar.gz` for a tag (the `VERSION` for a run
started by hand); link the run in the issue for the reporter. `python tools/gather_changelog.py --since <previous
test tag>` prints what the build adds since that tag, for its "New since" notes; it changes no files. The
contributors' section is only for releases.

For a release (which branch, and what goes into a patch: [releasing.md](releasing.md)):

1. On the release branch (`release-X.Y`), bump `VERSION`, run `python tools/gather_changelog.py --release <VERSION>`
   (what the What's new window shows beside the changes is in `changelog/highlights.md`: write it first; a run without
   `--release` lists what pull requests propose and the new mods), commit and push.
   The script prints the release notes from the `changelog/<PR>.md` files (grouped by area, in the release notes'
   order), adds them to the top of `CHANGELOG.md`, writes `release-notes.json` (the "What's new" data, with
   the earlier releases' from `changelog/releases/`, where it adds this one's) and deletes the
   gathered files ([changelog/README.md](../changelog/README.md)). Commit `release-notes.json` with the rest: the
   packages built from the tag carry it, and Setup's cleanup step writes `whats-new.json` into the game folder from it
   (`installer/whats_new.py`). A release without the file, or with an older release's file, still builds and installs
   as before: Setup writes no `whats-new.json` for a version the notes do not match. A release candidate's own
   tag (`test-X.Y.Z-rcN`) carries its notes the same way; other test builds (`test-*` tags) carry none.
2. Tag that commit `v<VERSION>` and push the tag. A tag that differs from `VERSION` stops the run. A passing run
   creates a draft release with the three packages and generated notes; put the printed notes above them, with an empty
   line between the two, and edit.
   Write the "For contributors" section where the printed notes ask for it
   ([changelog/README.md](../changelog/README.md), "For contributors"), and keep the `<!-- xcx: window end -->` line below it.
3. Prove the packages locally. `--prove` reads `generated/upd`, `build/extracted/upd` and `build/upd/shaders`, which are
   game-derived, so it never runs on a runner. It runs the probes, and `--probe-kernel` once more under each mitigation
   `tools/mitigated_run.py` can force (Windows; one the PC cannot enforce, such as shadow
   stacks without a CPU that has them, prints "not run here"). Its shader probes need a census: make one once, from the shaders a local
   2.0.0 build met in play (`build/upd/shader-programs.bin`). Download both packages from the draft, then:

   ```sh
   .venv-py314\Scripts\python tools\shader_census.py --version upd --played
   # Windows, with the zip unpacked to build/release/XCX-Setup
   .venv-py314\Scripts\python tools\make_release.py --out build/release/XCX-Setup --prove
   # Linux or WSL: run the AppImage with --appimage-extract, move squashfs-root to build/release/XCX-Setup-linux
   .venv/bin/python tools/make_release_linux.py --out build/release/XCX-Setup-linux --prove
   ```

4. Install from both packages with real game files and play the build.
5. Publish the draft (a person, on the release page or with `gh release edit v<VERSION> --draft=false --latest`), then
   merge the release branch into `master` through a pull request ([releasing.md](releasing.md)). Publishing also
   posts the release to the Discord server's GitHub channel, once that is set up (`.github/workflows/discord-feed.yml`
   runs `tools/discord_feed.py`; `python tools/discord_feed.py digest --dry-run` prints the channel's last daily list).
   A release from a tag without that workflow is only in the next daily list there.

Without Actions, the same two scripts build the packages locally; on Windows run `tools/build_xlate.py` first (the
script copies its output).

## Constraints

- The installer steps contain no Win32 calls: Linux runs the same steps with its own compiler ("Linux release").
- The window is a front end over the CLI (`python -m installer --game ... --lang ... --dest ...`), which prints one JSON progress event per line. Tests and CI use the CLI.
- Paths may hold any Unicode characters (a Cyrillic user name puts the temp and install folders under it). Every exe
  the setup runs or builds reads its arguments and paths as UTF-8 through an `activeCodePage` manifest: xcx.exe (`runtime/xcx.rc`), ninja (upstream). The Python steps write
  their files and logs as UTF-8, and `build_game.py` quotes paths with spaces on its Ninja command lines.
- A `.nup` whose data fails its hash checks or ends early stops the setup with `check.input_damaged`, which names the file
  and asks to copy it again. A sound `.nup` of another game or of the Switch 2 Edition stops it with
  `check.nup_other_game`, one with only add-on content with `check.nup_no_program`. A game that is gone midway (an unplugged drive) stops it with `check.input_missing`, and the
  installed ExeFS is replaced only by one that is whole. The installed RomFS goes only after the new one matched its
  hash, so a wrong game costs nothing; a write that fails after that needs the game again. When the install's `aoc` is a
  link, Setup replaces only the add-on content its record says it put there.
- Unsigned exe: SmartScreen warns on first start.

## Later

- Re-warm the driver cache on start after a move, GPU or driver change.
