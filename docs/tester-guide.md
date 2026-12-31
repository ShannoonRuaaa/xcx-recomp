# Tester guide: running XCX Recomp on your GPU

This guide is for testing the build on a GPU other than the developer's (AMD RX 9070). You build it from source with
your own copy of the game. Nothing from the game is in this repository, and nothing you build
from it may be shared.

## What you need

- Windows 10 or later, an x86-64 CPU with AVX2, about 60 GB free.
- A GPU with Vulkan 1.3 and `VK_EXT_external_memory_host`, with a current driver.
- Your own *Xenoblade Chronicles X: Definitive Edition* with the 2.0.0 update, as a folder with the extracted game
  (`exefs` and `romfs`, plus the optional add-on content in `aoc`) or a `.nup` file.

## Build

To test a branch in a game you already installed with XCX-Setup, you need no toolchain: check out the branch and run
`<XCX-Setup>\python\python.exe tools\dev_build.py --setup <XCX-Setup> --game <game folder> --install`
([building.md](building.md#dev-builds-in-one-command), "Dev builds in one command"). The next run of the setup puts the
release back. For a quick switch, `--install` keeps the exe it replaced as `xcx.exe.release`: rename it back to
`xcx.exe`.

- Back up `<game folder>\profile` first: it is the dev build's save folder, and a branch that breaks saving can
  damage your real saves.
- Only build branches you trust: the branch's own Python (`tools/`, `recomp/`) and the exe it builds run with your
  rights.

For a build of your own from source:

1. Follow [building.md](building.md): the toolchain, then build steps 1-6 (Python environments, `config.local.toml`
   with your own path, the import, the shader translator, lifting and linking, shader preparation). The result is
   `build\upd\xcx.exe` (or `build\<ver>\xcx.exe` if you passed `--version`).
2. Check the build without the game: `build\upd\xcx.exe --selftest` must print a pass.
3. To run the build on another of your machines, package a portable folder ([building.md](building.md), "Portable
   folder"). The folder holds game code: for your own machines only.
4. The installer ([installer.md](installer.md)) is the other route to a machine without the toolchain: it builds the
   game there from your own files.

## Run and collect the log

Every run writes its log to `logs\xcx.log` next to `xcx.exe`; the four runs before it are kept as `xcx.1.log` to
`xcx.4.log`, and Open log folder in the settings menu's Advanced tab (F1) shows them. Copy the log before you start the
game again. A file stops at 64 MiB. Started with `2> file`, the game writes its log to that file instead,
except under RecompLauncher, which keeps a copy of its own: the log is in `logs` there as well.

From `cmd.exe` in the repository root, with the validation layer on:

```bat
set XCX_VK_VALIDATION=1
build\upd\xcx.exe
```

`XCX_VK_VALIDATION=1` turns on the Vulkan validation layer (it comes with the Vulkan SDK). It makes the game slower;
do one run with it and one without (`set XCX_VK_VALIDATION=`).

Keep the window in the foreground: an unfocused window stalls the game. Shaders the preparation did not cover compile on first use, so
the first minutes of play can stutter.
Play into the open field (load a save, walk around for a minute, fight something if you can), then close the window.

## Choosing the GPU

A laptop with an iGPU and a discrete GPU, or two cards, lists every GPU at the top of the log (`vk: gpu 0: ...`).

- `set XCX_GPU_NAME=Radeon` picks the first usable GPU whose name contains that text (case does not matter).
- `set XCX_GPU_INDEX=1` picks GPU 1 from that list.

The line `vk: using gpu N: <name>` says which one ran.

## What to send back

1. `logs\xcx.log` from each run. It contains no keys and no game files. The lines that matter most start with
   `vk caps:` (GPU, driver, features and the fallbacks taken), `vk: gpu`, `validation` and `gfx_shader:`.
2. GPU model, driver version, CPU, RAM, and whether it is a laptop. Copy system info in the settings menu's Advanced
   tab (F1) puts these and your changed settings on the clipboard. Say which game update you ran.
3. What you saw: how far it got (menu, loading, field), roughly how smooth it ran, and screenshots of anything wrong
   (black or missing areas, flickering, wrong colours, missing grass). Win+Shift+S is fine.
4. If it crashed, froze or closed by itself: what you were doing, and a bug report (F1 > Advanced > Make a bug report,
   after a restart if needed), which packs the crash reports and the last two logs. A freeze gets a report while the
   game runs, and a run that ended without one gets it at the next start ([crash-reports.md](crash-reports.md)).
5. For a bug you can trigger again: a recording of your input (`set XCX_INPUT_RECORD=input.txt`, see
   [controls.md](controls.md), "Scripted input") and the save you started from.

## Steam Deck

[steam-deck.md](steam-deck.md) has the recommended setup (the Linux build, and the *Advanced* setting that lets the Deck
hold its 40 fps limit), the measurements behind it and the reports that still help: busy places with the performance
overlay (L3 + R3), and a long session on battery.

## Switches for the developer's questions

Only set these when asked; each forces a fallback the build picks by itself on GPUs that need it.

| Variable | Effect |
|---|---|
| `XCX_VK_NO_FLOAT64=1` | Translate shaders without 64-bit floats |
| `XCX_VK_SSBO_ALIGN=64` | Treat storage buffers as needing 64-byte alignment |
| `XCX_VK_SUBGROUP_PIN=0` | Do not pin shaders to 32 lanes; tell the translator the GPU's own subgroup size |

Each switch makes the first launch translate every shader again.
