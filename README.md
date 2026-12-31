# XCX Recomp

<a href="https://recomplauncher.com/game/xcx-recomp"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>
<a href="https://discord.gg/AHdrBzVWJs"><img alt="Join our Discord" src="https://img.shields.io/badge/Discord-Join%20us-5865F2?style=for-the-badge&amp;logo=discord&amp;logoColor=white" height="48"></a>

**XCX Recomp** is a static recompilation of *Xenoblade Chronicles X: Definitive Edition* (Nintendo Switch, 2025) into a native x86-64 application for Windows and Linux ([docs/architecture.md](docs/architecture.md)). It is a fork of [TotK Recomp](https://github.com/valentderah/totk-pc-recomp) by Valiantsin Dzerakh.

> [!IMPORTANT]
> **No game files are included.** You need your own legally obtained copy of *Xenoblade Chronicles X: Definitive Edition*, dumped from your own console: the base game and the 2.0.0 update (the add-on content is optional). Instructions for obtaining those files will not be provided.
>
> The game is built from your files on your machine, so the result contains the game. It is for your own use. Do not share it.

## Status

Early development. New Game, cutscenes and gameplay run on Windows and Linux, the Steam Deck included, with sound, text and the menu, at 60 fps by
default (30 to 360 in the settings; above 60 is experimental).

Report problems as issues, following [CONTRIBUTING.md](CONTRIBUTING.md). Ideas and feature requests go to
[Discussions > Ideas](https://github.com/jmars125/xcx-recomp/discussions/categories/ideas).

Want to try new versions early? Test builds are announced in #testing on [our Discord](https://discord.gg/AHdrBzVWJs); pick
*New test builds* under *Channels & Roles* to get a ping for each one. #help is there for questions about setup and mods.

## Features

- Native code, not emulation
- Update 2.0.0 and the Exploration Support Package add-on content
- XCX-Setup for Windows and Linux: builds the game from a folder with your extracted 2.0.0 game (`exefs` and `romfs`), or a `.nup` file of it
- Settings menu (F1) and performance overlay (F10)
- Mods from inside the game: the [Mod Catalog](docs/mod-catalog.md) installs them, updates them and turns them on and off, and nine come with the game
- [Simulated online](docs/sim-online/README.md): squads, squad tasks and the Player List with no server
- [Co-op with friends](docs/coop-with-friends.md) on other computers, or in [split screen](docs/split-screen.md) on one Windows PC (alpha)
- [Ultrawide](docs/ultrawide.md) and other screen shapes
- [Updates from inside the game](docs/in-game-updates.md)
- HDR10 output with peak, game and HUD brightness settings
- Keyboard, mouse and gamepad
- Surround sound on 5.1 speaker systems

XCX Recomp is more than a port. It fills in what a PC version would otherwise lose, and adds things you won't find in any other version of the game. **[See everything it adds](docs/README.md)**.

## Menu languages

**F1 → Game → Menu language** changes the settings and performance overlay immediately.
Automatic follows the system language. The game text, keyboard and voices remain independent.
Missing entries use English. Chinese, Japanese and Korean need a system font. On Ubuntu install
`fonts-noto-cjk`. If a font is missing, the menu uses English without changing your preference.

Additional menu translations are machine-assisted. Corrections are welcome, especially from native speakers.
Please include the language, the setting and the wording you suggest.

## Making mods

A mod can change the game's files, run a script in Lua, or both, on Windows and Linux. A Lua mod needs no compiler: it can add settings and buttons to its page in the Mod Catalog, react to what happens in the game and give the player items. Start with the [mod-author guide](docs/mods/README.md).

## Installing

You need:

- **The game with its 2.0.0 update:** a folder with the extracted game (`exefs` and `romfs`), or a `.nup` file
- **Windows:** Windows 10 or later
- **Linux:** kernel 6.7 or later and glibc 2.34 or later (Ubuntu 22.04, Debian 12, Fedora 35, SteamOS 3 or newer have that glibc; check the kernel with `uname -r`)
- **Both:** an x86-64 CPU with AVX2, a GPU with Vulkan 1.3 and `VK_EXT_external_memory_host`, and about 21 GiB free during setup (18 GiB after)

On a CPU without AVX2 but with SSE4.2 and POPCNT (most since Intel Nehalem, 2008, and AMD Bulldozer, 2011), Setup builds a slower version of the game by itself. [Tested systems](docs/tested-systems.md) lists the frame rates players get.

### Windows

1. Download `XCX-Setup-<version>-windows.zip` from [Releases](../../releases/latest) and unpack it.
2. Start `XCX-Setup.exe`. If SmartScreen warns about an unsigned app, choose *More info*, then *Run anyway*.
3. Pick your game folder or `.nup`, the language and an install folder, and press *Start*. The setup builds the game once.
4. Press *Play*, or start `xcx.exe` from the install folder. Started again, `XCX-Setup.exe` opens on *Play* while the build is current.

### Linux and Steam Deck

1. Download `XCX-Setup-<version>-linux.AppImage` from [Releases](../../releases/latest). On a Steam Deck, do this in Desktop Mode.
2. Make it executable (its *Properties > Permissions*, or `chmod +x`) and start it.
3. Pick your game folder or `.nup`, the language and an install folder, and press *Start*. The setup builds the game once.
4. Press *Play*, or start `xcx` from the install folder. *Create desktop shortcut* and *Add to applications menu* on the *Play* tab make a launcher for it.

If AppImages don't run on your system, unpack `XCX-Setup-<version>-linux.tar.gz` and start `xcx-setup` in it. Use the Linux version on Linux, not the Windows one through Proton. Steam Deck settings: [docs/steam-deck.md](docs/steam-deck.md).

### Updating

From 0.3.0 on, the game says when a newer release is out and can install it for you: F1, then the version at the top right ([In-game updates](docs/in-game-updates.md)). Started from RecompLauncher, the launcher installs it.

From an older version, or whenever you prefer: download the newer Setup for your system, start it, pick the same install folder and press *Start*. On Linux, make the new AppImage executable first. Saves and settings are kept, and steps that did not change are skipped. Setup does not ask for the game again, whatever files the folder was first installed from.

### Installing mods

Press F1, open **Mods** and choose **Open the Mod Catalog**. [Installing a mod](docs/installing-a-mod.md) goes through it one step at a time, for Windows, Linux and Steam Deck. If you used mods or Target Lines in 0.2, read [Coming from 0.2](docs/mod-catalog.md#coming-from-02).

### Settings and more

Settings are in the F1 menu and in `xcx.ini` ([xcx.ini.example](xcx.ini.example) lists every key), or for one run on the command line (`xcx.exe --fullscreen --set fps_limit=40`, on Linux `./xcx` with the same options, [docs/command-line.md](docs/command-line.md)). Controls: [docs/controls.md](docs/controls.md). Started from [RecompLauncher](https://recomplauncher.com), the game reports Recomp Achievements ([docs/achievements.md](docs/achievements.md)).

On RecompLauncher, a new release shows on the game's GitHub page right away, and the launcher offers it as an update once its store has checked it. *Install Anyway* gets it sooner, but pauses the launcher's automatic updates for the game until you're back on the newest version.

The [documentation](docs/README.md#settings) explains the settings in more detail.

How the game's file reads work, and the two bugs around them the recomp corrects: [File reads](docs/file-reads.md).

## Low memory mode

Enable **F1 → Advanced → Textures and memory → Low memory** and restart, or launch once with `--set low_memory=1`.
This reduces Vulkan allocation and upload block sizes, limits the cache of released textures with their own
storage to 16 MiB and uses one shader worker per stage by default. Explicit worker settings take priority.
Loading can take longer and some scenes may stutter. Total memory still depends on the scene and driver.

## People

<!-- people: written by tools/credits.py from runtime/credits.inc; edit that file, then run it with --write -->

**Collaborators**

- [jmars125](https://github.com/jmars125): Started XCX Recomp and leads it: the recompiler and the Vulkan renderer, DLSS and the upscalers, HDR, ultrawide, XCX Setup (install, updates, Play), the mod manager and the mods library, loose game-file mods, code cheats, crash and bug reports, and most of the original settings
- [TechnoOerba](https://github.com/TechnoOerba): Mods that work together: the Mod Catalog and most of its first mods, Nexus Mods installs, mods merged at run time (data tables, map pieces, file patches), WebAssembly mods and mod rules, and mods that add regions, enemies and collectibles of their own, with the region mod guide. Updates from the game and What's New. Simulated online, the Online modes and how co-op plugs into them, split-screen co-op on one PC (after Fainted93's split-screen launcher), and co-op stability fixes. Draw distance (grass, objects, crowds), grass bending, ambient occlusion, bloom, depth of field, rain droplets, day and night, shader preparation, water reflections, stick dead zones, battle results, battle spoils and battle music, 5.1 sound, and frame-rate fixes above 30 fps. Test hooks that let scripts drive the game: menus, warps, weather, time of day, game state and performance, and the generator of test saves
- [WarpedEdge](https://github.com/WarpedEdge): An early co-op before the current engine, the game's own Online and squad screens opened up for co-op, room size, and rooms that carry on when their creator leaves. Lua mod support with hooks into those screens. The name entry and controller keyboard, button icons and their styles, Data > Load in the F1 menu, hair sparkle fixes, and the character creator's hairstyles and facial hair, with the modify tool hair/facial for more user customization

**Contributors**

- [Fainted93 (m90403 on GitHub)](https://github.com/m90403): Development of the seamless open-world co-op engine, including player synchronization, shared combat, Skell synchronization and multiplayer progression, the shared world, enemies and companions, and encrypted rooms between computers, opened with an invite
- [ShannoonRuaaa](https://github.com/ShannoonRuaaa): Nine menu languages, the interface fit for wide screens, 72 and 80 fps limits, a walk key, low memory mode, the frame queue, Vulkan memory diagnostics, screen-space ray ambient occlusion, movie shape keeping, background gamepad input, play time, color adjustment and audio device selection
- [HK47196](https://github.com/HK47196): Game speed that stays right above 30 fps: hair and cloth, weather, Skells, the camera, cutscenes and events. Pausing in the background, shadow and texture fixes, less CPU work in the renderer, render targets above 1080p, HDR10 on Wayland, tools and docs that default to game version 2.0.0, and the squad and co-op room design
- [JulienLEUILLIER](https://github.com/JulienLEUILLIER): AMD FSR 4 and FSR 3.1, the shared upscaler layer they plug into beside DLSS, clean edges on moving characters with DLSS and FSR, the HDR shadow curve, and a fix for RDNA 4 GPUs
- [Xarishark](https://github.com/Xarishark): RecompLauncher support: setup without a window, game files handed over by the launcher, and its settings reaching the game. Setup from a .nup file
- [wdiasjunior](https://github.com/wdiasjunior): The Linux port: the runtime built and run natively on Linux, the Linux setup as an AppImage, the Steam Deck profile, picture fit on screens of other shapes, and cleaner shadows on AMD and Intel GPUs
- [Zey0829](https://github.com/Zey0829): The Simplified Chinese menu
- [valentderah](https://github.com/valentderah): TotK Recomp, which XCX Recomp is forked from. Here: stability on AMD GPUs, reports when the GPU is lost, 3D compressed textures, Linux fixes, and faster code for the game itself (about 12% less CPU time)
- [s-ilent](https://github.com/s-ilent): Anisotropic filtering
- [ulvvi](https://github.com/ulvvi): Overdrive music: the idea, and where the game starts the Overdrive theme
- [simonwjackson](https://github.com/simonwjackson): Linux builds from folders with special characters in their path
- [GJJS](https://github.com/GJJS): The performance overlay scale
- [lcd1232](https://github.com/lcd1232): Font rendering in the Linux setup
- [tuwary](https://github.com/tuwary): An alpha-to-coverage fix for older AMD GPUs
- [Quirkynoodle](https://github.com/Quirkynoodle): The fix for burnt-out daylight: found why the game's exposure was stuck at its brightest, and wrote the change that corrects it
- [h-a-forster](https://github.com/h-a-forster): A large CPU saving on Linux: each thread asks for its id once, not on every lock
- [Eaise](https://github.com/Eaise): The cheat to ignore level requirements for ground gear

Each setting in the F1 menu names who added it under its description; the Credits tab lists the people above, the authors whose mods the mod library lists, the projects below and the community cheat list's authors.

<!-- people: end -->

## Credits

XCX Recomp builds on the projects below. What was taken from each, with its license, is listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

- [TotK Recomp](https://github.com/valentderah/totk-pc-recomp) by Valiantsin Dzerakh, the project XCX Recomp is forked from
- [LAS Recomp](https://github.com/peiikai/LASRecomp)
- [MacNativeGames](https://github.com/ly05010419/MacNativeGames)
- [d2r-mobile](https://github.com/jhaizhou-ops/d2r-mobile) and [nxnative](https://github.com/seedds/nxnative)
- [SavageWindRecomp](https://github.com/Revivedx/SavageWindRecomp)
- [Ryujinx](https://github.com/Ryujinx/Ryujinx)
- [deko3d](https://github.com/devkitPro/deko3d)
- [SDL 3](https://libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui), [AMD FSR 1](https://github.com/GPUOpen-Effects/FidelityFX-FSR), AMD's [FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) (FSR 3.1 and FSR 4), [Vulkan Memory Allocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator), [libopus](https://opus-codec.org), [libvpx](https://chromium.googlesource.com/webm/libvpx), [Zstandard](https://github.com/facebook/zstd), [Mbed TLS](https://github.com/Mbed-TLS/mbedtls), [WABT](https://github.com/WebAssembly/wabt), [libarchive](https://github.com/libarchive/libarchive)
- [Audune Prompts](https://audune.itch.io/audune-prompts) by Audune, the Xbox and PlayStation button artwork of the button icon styles. The adapted icons are credited under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). See the [asset notice](assets/appendage-glyph/audune/NOTICE.txt) for attribution and changes
- [Kenney Input Prompts](https://kenney.nl/assets/input-prompts) by Kenney, the keyboard, mouse and Steam Controller button artwork of the button icon styles (CC0)
- The [60FPS mod for XCX DE 1.0.1](https://github.com/Fl4sh9174/Switch-Emulator-Ultrawide-FPS-Mods) by Fl4sh_ and StevensND
- [Switchbrew](https://switchbrew.org) and the Switch homebrew community

## License

The project's own code is under the [MIT License](LICENSE); third-party code keeps its own license ([THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)). The license grants nothing for Nintendo's game.

XCX Recomp is an independent, non-commercial fan project, not affiliated with or endorsed by Nintendo. *Xenoblade Chronicles X* and *Nintendo Switch* are trademarks of Nintendo; Xenoblade Chronicles X is developed by Monolith Soft.

## Building from source

[docs/building.md](docs/building.md) lists the toolchain and the steps. Everything the build writes stays under `build\` and `generated\`, which git ignores; run `tools/check_content.py` before a commit. Testers: [docs/tester-guide.md](docs/tester-guide.md).

To try a branch in a game you installed with XCX-Setup, without the toolchain: clone the repository, check out the branch and run `<XCX-Setup>\python\python.exe tools\dev_build.py --setup <XCX-Setup> --game <game folder> --install`. The first build takes a few minutes; after a change, a rebuild takes seconds ([docs/building.md](docs/building.md#dev-builds-in-one-command), "Dev builds in one command"). `--install` keeps the replaced exe as `xcx.exe.release`; renaming it back restores the release's exe, and the next setup run restores the rest.

Back up `<game folder>\profile` before installing a dev build: it is the build's save folder, and a branch that breaks saving can damage your real saves. Only build branches you trust: the branch's own Python (`tools/`, `recomp/`) and the exe it builds run with your rights.

Most of the code and documentation is written by AI coding agents (Claude Code) under the maintainer's direction; the maintainer plays every build and decides what is merged. [AGENTS.md](AGENTS.md) holds the rules they work under.
