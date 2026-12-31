# XCX Recomp

Static recompilation of *Xenoblade Chronicles X: Definitive Edition* (Switch, ARM64) into a native Windows x86-64 exe with a Vulkan renderer. Design: [docs/architecture.md](docs/architecture.md). Toolchain, build commands and tests: [docs/building.md](docs/building.md).

In-game menu: the Data row with Save and Load is in [docs/menu-load-game.md](docs/menu-load-game.md); the row tables, handlers and message lookup it relies on are in [docs/menu-rows.md](docs/menu-rows.md).

## Game content boundary

This repository is public. Game data lives outside it and every derived file stays in ignored folders.

- The user's game path is in `config.local.toml` (ignored). The tools take an extracted game folder or a `.nup`; none of them reads keys, and no tool that needs them is added.
- Everything extracted or generated goes under `build/` or `generated/`. The one exception is the execution profile of
  the profile-guided build, `tools/data/pgo/` ([docs/building.md](docs/building.md), "Profile-guided build").
- Every file the code generator emits carries the marker defined as `GENERATED_MARKER` in `tools/check_content.py`.
- Run `python tools/check_content.py --staged` before proposing a commit. It is the same check CI runs.

## Reusing code

`refs/` holds the upstream checkouts (`tools/fetch_refs.sh` recreates it). Read-only.

- Copy only MIT, BSD, ISC, zlib or Apache-2.0 code, keep its header, and add a row to `THIRD_PARTY_NOTICES.md`.
- yuzu, suyu, OpenSmash-Ultimate and other GPL code: read for behaviour, write our own.
- `tools/vendor/` stays byte-identical to upstream; changes for our use go in our own files.

## Code

- Build C with MSYS2 UCRT64 Clang (`C:\msys64\ucrt64\bin`). Generated C uses GNU extensions, so `cl.exe` is out. Call Ninja from that directory by full path or put it first on PATH.
- Two Python environments: `.venv` (3.12) for the lifter and the build, `.venv-py314` for the import and shader scripts, which need `compression.zstd`.
- Generated C is never edited by hand: change the generator (`recomp/`).
- Rebuild with `tools/dev_build.py`: lift and compile in one command, only what changed; `--game` and `--install` for a game folder the installer made ([docs/building.md](docs/building.md), "Dev builds in one command").
- Every lifter change passes the differential tests against Unicorn ([docs/building.md](docs/building.md), "Checks"). After changing `recomp/jumptables.py`, `tests\jumptables_check.py` reports 0 disagreements on 2.0.0.
- `recomp/layout.py` alone decides module bases.
- Graphics bugs: [docs/maxwell.md](docs/maxwell.md) lists the Maxwell behaviour the Vulkan path must match and the XCX bugs other ports fixed.
- Hot paths (each draw, image or texture the game submits, pipeline and shader lookups, the per-frame update, input polling) run hundreds of times a frame: keep the work per call small and constant, return first when the feature is off, and cache anything costly per resource. An overlay finds its target once and redraws only when it changes (#136: checking every image cost a third of the frame rate in 0.1.18). Measure the frame rate in the same scene before and after, with the frame limit off, and give both numbers.
- Changing a game screen (text, labels, menu sounds, buttons a screen reports, text entry): [docs/ui-widgets.md](docs/ui-widgets.md) lists the game functions and what did not work. [docs/ui-testing.md](docs/ui-testing.md) shows how to check the result with scripted input and screenshots.
- Game screens (menus and other screens the player sees): start with the game's own widgets, drawn by the game itself, by hooking the data it builds them from (item arrays, icon ids, textures as they are uploaded). The feature then follows the game's layout, aspect ratio, text and controller handling, and players can use it from the game's own menus. Use a host overlay, ImGui or both when the feature specifically calls for one, or when the game has no screen for it, and say why in the code and the docs.
- A new setting gets a credit line under its row naming the person who built it, never the AI tool; code ported or reworked from someone else credits them in that line and with `Co-authored-by:` in the commits. Never move the credit for someone's work to anyone else unless they agreed to it; the descriptions of what people built (`runtime/credits.inc`) are brought up to date at each release ([runtime/cfg_rows/README.md](runtime/cfg_rows/README.md), "Credits").
- Comments say what the code does and why, in words that stand on their own. Cite our code by file plus function (a line number may follow as a hint) and upstream code by project, file and function: `refs/` moves, so its line numbers rot. Commit hashes belong to the attribution of copied code.

## Writing

Code, comments, docs and commit messages are in English. Commit messages are plain sentences without type prefixes.

## Pull requests

The rules for size and order are in [CONTRIBUTING.md](CONTRIBUTING.md), "Pull requests".

- When the work is more than one pull request, propose the split before writing code: the pieces, their order, and how
  each one is tried or tested without the later ones. For a big feature, draft a design issue for that
  ([docs/ideas-and-designs.md](docs/ideas-and-designs.md)), and keep its table and status line current as pieces land.
- Build the first piece and offer to open it before you start the next.
- A change you can see in the game gets screenshots in the pull request description (CONTRIBUTING.md, "Pull
  requests"). Take them yourself with `XCX_SHOTS` and `XCX_SHOTS_FULL=1`, with `hdr = 0` (in HDR the pictures clip
  highlights), on a disposable profile ([docs/ui-testing.md](docs/ui-testing.md) says how to pick the frames): before
  and after from the same spot for graphics, the new screen or row for UI. Point `XCX_SHOTS_DIR` outside the repository
  and hand the pictures to the contributor to attach; never commit them.
