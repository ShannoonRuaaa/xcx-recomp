# Installer

A public release that turns the player's own game files into a playable XCX folder. The release carries no game
data and no code derived from the game: the installer builds the game on the player's machine. The installed folder
holds only the game; the installer and its tools stay outside it.

## What the player does

1. Downloads `XCX-Setup-<version>-windows.zip` from GitHub Releases (none is published yet), unpacks it anywhere and
   starts `XCX-Setup.exe`.
2. Picks:
   - the base game (XCI or NSP) and the 1.2.1 or 1.4.3 update (NSP), or the same compressed (XCZ, NSZ);
   - their `prod.keys`;
   - or, in place of those files, a game they already extracted (Folder... next to the base game): `exefs/` and the
     RomFS of the updated game. It needs no update file, and `prod.keys` only for add-on content (issue #175);
   - the game language and the install folder.
3. Waits for the setup, one time. The window shows each step and its progress.
4. Plays: **Play** on the finish screen, `xcx.exe` from the install folder, or `XCX-Setup.exe` again, which opens on
   a Play screen while the folder holds a finished build of its release ([command-line.md](command-line.md),
   "XCX-Setup"). The source NSP or XCI can be deleted.

![The Setup window working through its steps with a progress bar.](images/installer-run.webp)
*Setup running its steps*

The install folder (`main.c` `portable_paths()` reads this layout; it stays portable):

```
<install folder>/
  xcx.exe, SDL3.dll, libopus-0.dll, xcx_xlate.exe
  nvngx_dlss.dll                 NVIDIA DLSS, downloaded by the setup's DLSS step when the player keeps it ticked
  amd_fidelityfx_loader_vk.dll, amd_fidelityfx_upscaler_vk.dll   AMD FidelityFX (FSR 4) for upscaler = fsr4,
                                 downloaded by the setup's FidelityFX step on an AMD GPU (Linux:
                                 amd_fidelityfx_upscaler_vk.so, fsr4up-vk built there by that step)
  licenses/                      AMD-FidelityFX-SDK-license.md, with them; on Linux also fsr4up-vk-LICENSE and
                                 fsr4up-vk-THIRD_PARTY_NOTICES.md
  xcx.ini                       language; the other keys as commented defaults (xcx.ini.example)
  exefs/, romfs/                 extracted from the player's files
  profile/                       saves; xcx.exe takes the profile/ next to it before the path baked in at
                                 build time, so a moved folder keeps its saves (issue #247)
  logs/                          xcx.log of the last run, xcx.1.log to xcx.4.log of the runs before it
  shader and pipeline caches     prepared by the setup
  xcx-install.json              what built this folder: release version, input hashes, finished steps
```

## Updating the port

The player runs a newer installer on the same folder. It reads `xcx-install.json`, keeps `romfs/`, `exefs/`,
`profile/` and `xcx.ini` after checking their hashes, rebuilds `xcx.exe` and re-prepares the shaders. A newer
release that changes nothing game-derived skips the rebuild.

The window starts filled in from the last install it ran (issue #155): the install folder, the base game, the update,
the add-on content and the keys file, so an update is one click on Start. A new release unpacks into a new folder, so
the paths live outside it:

- `setup.json` points at the last install folder and keeps the paths of its last Start (`installer/recent.py`). The
  window writes it when Start passes the form's checks. On Windows it is `%APPDATA%\XCX Recomp\setup.json`. On Linux,
  which writes nothing outside the install folder by default, the unpacked tarball keeps it in its own folder
  (`XCX-Setup/setup.json`), the AppImage keeps none (its folder is a read-only mount), and a repository checkout uses
  `$XDG_CONFIG_HOME/xcx-recomp/setup.json` (default `~/.config`). `XCX_SETUP_RECENT=<file>` names the file instead, on
  any system: set it to make the AppImage remember. Under RecompLauncher (`RECOMPLAUNCHER=1` with
  `RECOMPLAUNCHER_DATA` set) it is `setup.json` in the launcher's data folder for the game, on every system, so the
  launcher keeps it with the game.
- The install folder's `xcx-install.json` records `"paths"`, the files the last run named (`--game` as given, not what
  it resolved to; a run given only `--dest` keeps them). The CLI writes them, so a run from RecompLauncher or a script
  counts too, and picking another install folder in the window fills the empty fields from that folder.

The folder's record wins over the per-user file. Only paths are stored, never the contents of the keys file. A path
that moved or is gone, or an install folder without `xcx-install.json`, leaves its field empty, and the window waits at
most 1.5 seconds for these checks (a path on a disconnected network share can block). Delete `setup.json` to forget.

Given another update file than the recorded one (1.2.1, then 1.4.3), the installer extracts and builds again from it and
keeps `profile/`. Saves carry over both ways: 1.4.3 converts a 1.2.1 save on load, and 1.2.1 loads the saves 1.4.3 wrote.

## Mods

![Setup's Mods window listing library mods and installed mods.](images/installer-mods.webp)
*Setup's Mods window*

**Mods** (on the first screen and the finish screen) opens the mod manager for the install folder in the form
(`installer/gui_mods.py` over `installer/mods.py`; `python -m installer.mods --dest DIR ...` is the same from a
console). It lists the mod library, [jmars125/xcx-recomp-mods](https://github.com/jmars125/xcx-recomp-mods), next to
what is in `mods/`:

- The library publishes two lists. `index.json` (format 2) holds only what every released manager can install: Lua
  mods and zips downloaded from their link; the game's F1 Mods tab and Setup 0.1.21 read it. `index-3.json` (format 3)
  holds every entry, also those below that only this manager installs (downloaded from their page, in parts, or RAR);
  Setup reads it, and `index.json` when the library has no `index-3.json` yet. The game reads only its authors and mod
  names from it, for the F1 menu's Credits tab (`runtime/mod_library.c`, `modlib_authors`). An entry or part with a field of the
  wrong type, or an id another entry already has, is left out.
- Lua mods are hosted in the library; each file is checked against the size and SHA-256 in the index. They
  are on when listed in `mods/enabled.txt` and apply when the game starts.
- Game-file mods are listed by link: the manager downloads the archive from the author's page (GameBanana), checks
  its size and SHA-256, and unpacks its `romfs/` (or `romfs/mod/`) folder into `mods/<id>/romfs/`; `exefs/` is left
  out. **Add archive...** does the same for a zip or RAR the player downloaded. They are on when listed in
  `mods/romfs-enabled.txt`, which the game reads again twice a second (`runtime/romfs_mods.c`), so they switch while
  it runs.
- What the game reads from a mod's own folder rather than from its `romfs/` goes to `mods/<id>/` with it, from beside
  the archive's `romfs/` folder (or from the top folder, for an archive without one): the mod's `mod.json`, which
  names its regions, flags, rewards and rows ([mod-state.md](mod-state.md)), its `cheats/` for the Cheats tab (a
  cheat that changes code is built in at the next Setup run, like any cheat file put in `mods/`), its `minimap/`
  tiles for the field minimap and `mapscreen/` tiles for the map screen ([regions.md](regions.md), "The minimap's
  picture") and its `collectopedia/` pictures for its collectibles
  ([collectopedia-pictures.md](collectopedia-pictures.md)). The names match in any case and are installed as the game
  spells them. An archive with two `romfs/` folders has no one folder of the mod, so nothing is taken from beside them.
  The game's F1 Mods tab does the same for the zips it installs. Releases up to 0.1.23, Setup and game alike, unpack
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
  off one by one. Setup and the game's Mods tab both show the entry as "N of M parts on", of the parts installed.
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
  since it is the one value the script trusts; the reviewer compares it with libarchive's.
- An archive without a `romfs/` folder is read by `installer/mod_layout.py`: with the install's game files at hand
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
  `romfs` folder from `MOD_ROOT` (`mod.json`, `cheats/`, `minimap/`, `mapscreen/`, `collectopedia/`, in any case) moves
  to `mods/<id>/` first, never over a name already there; when that fails, the `romfs` folder stays where it was (a
  folder named after the mod also keeps its name), the line says so, and the next listing tries again. A mod already in
  `mods/<id>/romfs/` is left as it is, so there the names must be spelled as the game opens them on Linux; a mod an
  older Setup or game moved keeps its `mod.json` where that left it (`mods/<id>/<folder>/mod.json`): move it up by hand.
  A folder neither manager can use (no `romfs` folder, two of them, another game's title ID, a Lua mod with a folder
  name that is not an id, a zip) gets a line saying why, in the F1 Mods tab and in Setup's Mods window.
  `installer/mods.py` and `runtime/mod_library.c` both carry these rules (`normalise`); `tests/mods_manager_test.py`
  checks they agree.
- An enabled game-file mod whose `mod.json` requires a capability the build lacks or has off is not loaded; the Mods
  window's State column says so in the F1 Mods tab's words, from what the game wrote at its last start
  (`mods/capabilities.txt`), or says what the mod needs when that file is missing or older than the game: [mod-state.md](mod-state.md),
  "Mods that need a capability".
- An enabled mod that is all or nothing and doesn't fit the game, or is made for another game version, shows "On, not
  applied at the last start" with the game's reason, from `mods/mod-status.txt`: [mod-all-or-nothing.md](mod-all-or-nothing.md).
- When two game-file mods have the same file, the one higher in `mods/romfs-enabled.txt` wins; a mod turned on goes
  to the top, and the F1 Mods tab's **Mod priority** list moves mods up and down. Data tables (`bdat/*.bdat`) that several
  of them have are merged instead (`runtime/bdat_merge.c`), table by table and row by row against the game's own
  copy, the higher mod winning where two change the same thing; the rules are in [bdat-merge.md](bdat-merge.md). The
  merged file and a report of every change left out or settled by priority go to `<profile>/bdat-merge/`, and the
  Mods tab shows them; `tests/bdat_merge_test.py` covers the rules. Content mods' region, flag, reward, site and row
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

The game's F1 menu has the same manager on its **Mods** tab (`runtime/mod_library.c`: WinHTTP downloads on Windows,
curl on Linux, `runtime/mod_zip.c` unpacks), with the same checks and folder layout, `MOD_ROOT` included, except
that it reads every name as UTF-8 and refuses one that is not (Setup reads a name without the zip's UTF-8 flag as
CP437), refuses a path of 1024 bytes or more than 128 parts, and compares case in ASCII only. Both write
`mods/<id>/library.ini` (name, author, version, kind; a part also group and group_name), so each sees the other's
installs and updates. Both also read a mod's own descriptions there (`description`, `description.ru`,
`description.zh-Hans`), and neither removes a mod the build ships, which the game lists in `mods/builtin-mods.txt`
([builtin-mods.md](builtin-mods.md)). Its list holds 64 mods; past that, the tab says how many are not listed.

Setup's look (`installer/theme.py`) takes the colors of the F1 menu (`runtime/ui/menu.cpp`, `style_init`).

## Setup steps

1. **Check** before writing anything: the files open with the keys, the update is 1.2.1 or 1.4.3 (by hash, as
   `tools/extract.py`), the keys are new enough for the update, enough space is free on the target disk (about 36 GiB at the peak of a
   first install, 20 GiB after it), the CPU has at least x86-64-v2 (SSE4.2, POPCNT), a Vulkan 1.3 GPU exists. Each
   failure is one clear message. Without AVX2 (x86-64-v3) there is a warning instead: the game is then built for
   x86-64-v2 and runs slower. When any step below is going to change the install folder and that folder's game runs,
   the run stops first with "close the game" (`steps.py`, `Check.game_closed`), on Linux too, where nothing locks a
   running exe; a run with nothing to change goes on.
2. **Extract** ExeFS and RomFS into the install folder and verify the hashes.
3. **Lift** the ExeFS to C (`recomp/gen.py`, `recomp/patches-v121.txt` or `patches-v143.txt`) into a temp folder next
   to the installer.
4. **Compile** the generated C, `modules.c`, `romfs.c`, `patches.c` and `ov_zstd.c` (they bake the per-install layout, RomFS
   hashes and the game version's patch page) and link
   them with the prebuilt runtime library into `xcx.exe` (`build_game.py --runtime-lib`; about 3 min on 24 cores).
5. **Prepare** the shaders in the install folder. The translator goes next to `xcx.exe`; then one of the window's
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
6. **DLSS** (the window's tick box, on by default, or `--dlss`; Windows with an NVIDIA RTX GPU): download
   `nvngx_dlss.dll` from NVIDIA's own DLSS SDK repository (github.com/NVIDIA/DLSS, a pinned tag, NVIDIA RTX SDK
   license) into the install folder and check its size and SHA-256 (`steps.py`, `Dlss`). The release does not ship
   the library; NGX loads it from the folder of xcx.exe for `upscaler = dlss`. A DLSS library already in the folder (a
   newer one the player put there) is kept. Without an RTX GPU the step only logs and does nothing; a failed download
   warns, the game runs without DLSS, and the next run of the setup tries again.
7. **FidelityFX** (the window's tick box "Get AMD FSR 4 for AMD Radeon graphics cards", on by default, or `--fsr4`;
   `steps.py`, `Ffx`): the library the game loads for `upscaler = fsr4`, into the install folder. The release carries
   nothing from AMD; the step fetches it as the DLSS step fetches NVIDIA's. It runs only when the name of one of the
   Vulkan devices the check found contains "AMD" or "Radeon" (which of them FSR 4 runs on, the game learns from the
   library); otherwise it writes one log line and does nothing, and checks again on every setup run, so a GPU added
   later gets it. `--fsr4-any-gpu` (command line only) runs it on any GPU, to test the game with the library on a GPU
   without FSR 4.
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
   The SDK's licence (both DLLs are under its MIT terms), downloaded first, goes to the folder's `licenses/` as
   `AMD-FidelityFX-SDK-license.md`; on Linux fsr4up-vk's `LICENSE` and `THIRD_PARTY_NOTICES.md` (its notices for the
   AMD code and data it carries) go there as `fsr4up-vk-LICENSE` and `fsr4up-vk-THIRD_PARTY_NOTICES.md`, and the build
   does not start when the source lacks them. The libraries are put in place last, so a failed download or build leaves
   the old ones. A library in the folder that is neither the pinned one nor what the last run installed is the player's:
   it is kept, with a warning, and the other DLL is still fetched. A failed download or build warns: the game runs
   without FSR 4 (the upscaler setting keeps the game's FXAA and the log says why), and the next run of the setup
   tries again. The step's key is the option and the pins, so a release with new ones fetches again; a library
   deleted from the folder comes back on the next run. To remove the libraries, untick the box (or leave out `--fsr4`)
   and run the setup, then delete them (`amd_fidelityfx_*` in the install folder): with the step off, the setup leaves
   them where they are and fetches nothing. An install made by RecompLauncher cannot do this: the launcher always
   passes `--fsr4`, so on a PC with an AMD GPU deleted libraries come back at the next setup run it starts.
8. **Clean up** the temp folder (generated C and objects, about 1.3 GB).

A canceled or failed setup resumes from the last finished step (`xcx-install.json`).

## Command line

`installer/` (stdlib only; `installer/layout.py` maps the release folder and, in a repository, the dev toolchain):

```
python -m installer --base FILE --update FILE --keys FILE --lang CODE --dest DIR [--root DIR] [--temp DIR] [--verify]
                    [--play [GAME ARGUMENTS...]]
```

- On a folder with `xcx-install.json` only `--dest` is needed; the game files only when the extraction must run again.
- For a launcher or a script (RecompLauncher passes them, `recomplauncher.json`): `--game PATH` takes the game file or
  a folder holding the base game, the update and the add-on content in place of `--base`, `--update` and `--dlc`,
  and sorts the files by content (`installer/game_files.py`); `--lang auto` keeps the language already in `xcx.ini`;
  `--dlss-file PATH` copies a DLSS library, only NVIDIA's release the download takes (`DLSS_SHA256`), instead of
  downloading one; `--fsr4` runs the FidelityFX step (step 7) as the window's box does, ticked by default there;
  `--progress-lines` prints `progress 0.4 Text` lines instead of JSON events. Empty values
  (`--dlc=`, `--update=`, a launcher's optional input left empty) count as not given.
- `--play` (`installer/play.py`): once the folder holds a finished build of this release, start the game and wait for
  it; the exit code is then the game's. A folder that already holds one, given no game files, starts at once without
  running the steps. With `--play`, arguments the installer does not know and all after a lone `--` go to the game
  (`--fullscreen`, `--set KEY=VALUE`, [command-line.md](command-line.md)); without it they are a usage error.
- NSZ and XCZ (`installer/nsz.py`): the checks read their NCA headers in place; the extraction first rebuilds each as a
  plain NSP in the temp folder (every NCA checked against its own name, a SHA-256), then goes on as with an NSP.
- An extracted game (`installer/extracted.py`): `--game FOLDER`, or a folder as `--base`, holding `exefs/` of the 2.0.0
  update and its RomFS as an image (`romfs.bin` or `romfs/romfs.bin`, hard-linked into the install when it can be) or as
  loose files (`romfs/`, an emulator's "Dump RomFS" with the update installed). No update file or keys are needed. The
  ExeFS and an image are checked by the same hashes as an extraction. Loose files are checked one by one against
  `tools/data/romfs-files-xcx-<version>.json` (the SHA-256 of each path, size and SHA-256 of each file, written from a
  verified extraction by `tools/romfs_files.py`) and packed into a new `romfs.bin`: `xcx.exe` reads the RomFS only at the
  offsets of its index, so the image need not be the cartridge's byte for byte.
- stdout: one JSON event per line, types `start`, `plan`, `step` (started, done, skipped), `progress` (step, phase,
  done/total/unit), `space` (bytes needed and free on the install disk and the temp disk), `warning`, `error`, `end` (`installer/events.py`). Messages are ids with parameters;
  `installer/text/en.json` holds their English text. The human-readable log goes to `<temp>/logs/`.
- Exit codes: 0 done, 1 failed, 2 bad command line, 3 canceled. The window cancels with Ctrl+Break to the
  installer's process group.
- Each step records a key over its inputs (runner.py). A step with the recorded key and intact output is skipped, so
  resume and update are one rule; output kept from another release is re-hashed first.
- Peak space on the install disk is about 36 GiB, not 22: the extraction copies both Program NCAs (16.3 GiB) next to
  the merged RomFS (15.9 GiB) before it deletes them. The check computes the exact figure.
- Window (`python -m installer.gui`, `installer/gui.py` draws, `installer/guilogic.py` decides): form, step list with
  progress, space line, collapsible log, Cancel (Ctrl+Break to the CLI's process group, then it waits for the exit),
  finish screen with Open folder and Play; a Play screen first when Setup finds a finished build of its release
  (`installer/play.py`, [command-line.md](command-line.md)). English or Russian, chosen from the Windows display language, switchable in the
  window; every sentence is an id in `installer/text/<en|ru>.json`. A folder with `xcx-install.json` needs only the
  folder. An extracted game folder as the base game (`Form.extracted_game`, `installer/extracted.py` find) goes to the
  CLI as `--base FOLDER` without `--update`; a folder that is no extracted game is refused in the form.
  `--selftest [--shots DIR]` builds every screen in both languages and closes itself. `--mods-index FILE|URL` gives
  the Mods window another library index (format 2 or 3; an `https://` link or a file), to try entries before they are
  published; the window says so in the warning color while one is in use.
- `tests/installer_gui_test.py`: event model, form, catalogs, cancel, the self-closing window and one end-to-end run
  of the CLI in `--verify` mode (needs `build/install-test` and `build/extracted/v121`; see its docstring).
- `tests/installer_play_test.py`: the finished-build marker, where Setup looks for one, the arguments the game gets and
  a fake game started from the window's and the CLI's `--play`.
- `tests/installer_test.py`: bookkeeping with fake steps. `tests/installer_e2e.py`: a dev-mode run with the files of
  `config.local.toml`.

## Release layout

The unpacked release; `tools/make_release.py` assembles it and `--zip` packs it:

```
XCX-Setup.exe        starts python/pythonw.exe -m installer.gui (installer/launcher/launcher.c, no console)
installer/            the installer: steps, CLI, window, en/ru text catalog
python/               Python 3.14.9 embeddable + numpy, lz4, cryptography, cffi, pycparser (+ tkinter for the window)
recomp/, tools/       the lifter and the build, extraction and shader scripts the steps run (copied from the repo)
llvm/                 llvm-mingw, x86_64-only subset (Apache-2.0 with LLVM exception; mingw-w64 parts permissive)
runtime/              libxcxrt.a, libxcxrt-v2.a (CPUs without AVX2) and the headers the generated code and
                      modules.c/romfs.c/patches.c include
bin/                  xcx_xlate.exe, hactool.exe, SDL3.dll, libopus-0.dll, ninja.exe, xcx-unpack.exe (RAR mods)
data/                 expected hashes; no shader list (XCX's seed is the census, tools/shader_census.py)
THIRD_PARTY_NOTICES.md
xcx.ini.example, VERSION  the default ini; the release string (the repository's VERSION plus the commit)
```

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
Desktop Mode. Building the release also needs Git, `make`, `pkg-config` and `file` (used by appimagetool).
Use Xvfb for the installer selftests on a headless machine. The bundled Tcl/Tk 9.0.4 is rebuilt with
Xft against the sniper sysroot so Russian text uses system TrueType fonts. The setup builds the game into the folder they pick, as on Windows, and the game is `xcx` there with
`libSDL3.so.0` beside it. The folder inside the AppImage:

```
AppRun                starts python/bin/python3 -m installer.gui (no bytecode written into the read-only mount)
xcx-setup             the tarball's start script: AppRun with the same arguments
xcx-setup.desktop, xcx-setup.png
installer/, recomp/, tools/, data/, licenses/, THIRD_PARTY_NOTICES.md, xcx.ini.example, VERSION   as on Windows
third_party/fsr4up-vk/   fsr4up-vk's source, which the FidelityFX step builds (Linux only)
python/               python-build-standalone 3.14 (with tkinter) + the installer's packages; a .pth puts the folder,
                      tools/ and recomp/ on sys.path
llvm/                 LLVM 23 (clang, lld, llvm-ar) and llvm/sysroot: the files of the Steam Runtime 3 "sniper" SDK the
                      game's compile and link read, and libstdc++'s headers (815 files, 12.6 MB) for the FidelityFX
                      step's C++ build of fsr4up-vk
runtime/              libxcxrt.a, libxcxrt-v2.a, headers, the install-side sources, xcx.png; deps/ with
                      the Vulkan headers, VMA and a static zstd
bin/                  xcx_xlate, hactool, ninja, libSDL3.so.0, xcx-unpack (RAR mods)
```

- What we compile is built against the sniper sysroot (glibc 2.31): the game, hostcheck, hactool and the translator
  need no newer glibc. The game links Opus, libvpx, zstd and libstdc++ statically and needs only glibc, the system's
  Vulkan loader and the SDL3 beside it. The setup itself needs glibc 2.34 (Ubuntu 22.04, Debian 12, Fedora 35,
  SteamOS 3): the official LLVM binaries and the `cryptography` wheel are built against it. `make_release_linux.py`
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
  window's Tk asks fontconfig for fonts, and fontconfig may refresh `~/.cache/fontconfig` as it would for any program.
- The window follows `LANG` for English or Russian, cancels through SIGTERM to the CLI's process group (the CLI handles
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
(`tools/check_release.py`), and on Linux also starts a fake build with `--play` through `AppRun` and `xcx-setup`. Downloads are kept in `toolchain/release-dl/`, each checked against its pin. A release run restores the PR checks' download cache from `master` (`tools/ci_cache_keys.py`) and saves none; everything in the packages is unpacked and built from those checked downloads in the run. In a local run and in the PR checks, the Linux hactool, `xcx_xlate` and Tcl/Tk builds in `toolchain/release-work/` are reused while their sources, the LLVM and the sysroot are unchanged (each tree's `.built` stamp); delete a tree to build it again.

For a test build, push a tag `test-<name>` on the commit to try (`git tag test-issue123 && git push origin
test-issue123`), or start the Release workflow on a branch from the Actions tab (`gh workflow run release.yml --ref
<branch>`). Either only builds and checks: no draft release is made. The packages are the run's artifacts, named
`XCX-Setup-test-<name>-windows.zip`, `XCX-Setup-test-<name>-linux.AppImage` and `-linux.tar.gz` for a tag (the `VERSION` for a run
started by hand); link the run in the issue for the reporter. `python tools/gather_changelog.py --since <previous
test tag>` prints what the build adds since that tag, for its "New since" notes; it changes no files.

For a release (which branch, and what goes into a patch: [releasing.md](releasing.md)):

1. On the release branch (`release-X.Y`), bump `VERSION`, run `python tools/gather_changelog.py --release <VERSION>`, commit and push.
   The script prints the release notes from the `changelog/<PR>.md` files (grouped by area, in the release notes'
   order), adds them to the top of `CHANGELOG.md` and deletes the gathered files ([changelog/README.md](../changelog/README.md)).
2. Tag that commit `v<VERSION>` and push the tag. A tag that differs from `VERSION` stops the run. A passing run
   creates a draft release with the three packages and generated notes; put the printed notes above them and edit.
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
   merge the release branch into `master` through a pull request ([releasing.md](releasing.md)).

Without Actions, the same two scripts build the packages locally; on Windows run `tools/build_hactool.py` and
`tools/build_xlate.py` first (`tools/make_release.py` copies their output).

## Constraints

- The installer steps contain no Win32 calls: Linux runs the same steps with its own compiler ("Linux release").
- The keys file path is passed to the tools; key values never appear in the UI, logs or files.
- The window is a front end over the CLI (`python -m installer --base ... --update ... --keys ... --lang ... --dest
  ...`), which prints one JSON progress event per line. Tests and CI use the CLI.
- Paths may hold any Unicode characters (a Cyrillic user name puts the temp and install folders under it). Every exe
  the setup runs or builds reads its arguments and paths as UTF-8 through an `activeCodePage` manifest: hactool
  (our patch, [building.md](building.md)), xcx.exe (`runtime/xcx.rc`), ninja (upstream). The Python steps write
  their files and logs as UTF-8, and `build_game.py` quotes paths with spaces on its Ninja command lines.
- A game file whose data fails its hash checks or ends early stops the setup with `check.input_damaged`, which names
  the file and asks to copy it again (`extract.DamagedFile`). A failed merge checks the base Program NCA alone to tell
  which file is damaged.
- Unsigned exe: SmartScreen warns on first start.

## Later

- Re-warm the driver cache on start after a move, GPU or driver change.
