# XCX Recomp documentation

Everything about XCX Recomp: what it adds to *Xenoblade Chronicles X*, how to set it up, how to make mods for it and
how it works. If you're new, start with the [headline](#headline-features) and [notable](#notable-features) features,
then look through [Settings](#settings) to see what you can change in the F1 menu.

Have an idea, or want to see what's being built next? Start with [From an idea to a feature](ideas-and-designs.md).

<!-- Headline features change how the game plays or bring back what it lost. Notable features are additions the game
     never had that players will notice, short of that. A setting that only tunes an effect or a window goes under
     Settings. Features in development builds only go under Work in progress.
     Headline and notable entries get a short pitch and link to their own pages. -->

## Headline features

### [Simulated online](sim-online/README.md)

Xenoblade X was built around being online: squads, the Player List, hourly squad tasks and more. The recomp can't
connect to the game's online servers, so on PC all of that would sit empty. Simulated online brings it back to life,
with more parts on the way.

Connect to Server works, and Quick Assignment puts you in a squad of BLADEs, each with their own name, look, class,
gear and habits. They log in and out through the day, get stronger over the weeks and take on the hourly squad task
with you. It all runs on your own computer, with no internet connection, in the game's own menus. It's off by
default: turn on **Online mode** in the F1 menu to try it (it needs game version 2.0.0).

### Co-op *(coming soon)*

Explore Mira with your friends. Co-op, a separate add-on in the works, brings real players into the same world.
Simulated online is built to work alongside it, so you'll be able to play among the BLADEs, with friends, or both.

## Notable features

### [Target lines](target-lines.md)

In a crowded fight it's hard to tell who's attacking whom. Target lines draw an arc from each fighter to its target,
colored by side, so you can follow the whole fight at a glance. It's off by default: turn it on in the F1 menu's Game
tab.

### [Every hairstyle in the character creator](character-creator.md) *(coming soon)*

Pick from all 122 hairstyles on any face, for either gender. The original game gives each face its own short list; this
opens the whole set, and a cut made for the other gender is fitted to your character's head.

## Settings

Each page covers one group of settings in the F1 menu: what each option does and its `xcx.ini` key.

| Page | What it covers |
|---|---|
| [Ultrawide](ultrawide.md) | game resolution, interface proportions and picture shape |
| [World detail](world-detail.md) | how far out grass, objects and crowds appear, and grass that bends as you walk through it |
| [Day and night](day-and-night.md) | how long a day lasts, dawn and dusk, how dark the night gets |
| [Effects](effects.md) | ambient occlusion, bloom, rain on the camera, depth of field |
| [Battle results](battle-results.md) | the EXP, the Battle Spoils window and the notices at the end of a fight |
| [Battle spoils](battle-spoils.md) | taking a fight's loot without the Battle Spoils window |
| [Target lines](target-lines.md) | arcs from each fighter to its target |
| [Battle music](battle-music.md) | keeping the field music playing through ordinary fights |
| [Surround sound](surround-sound.md) | stereo or 5.1 speakers |
| [Cheats](cheats.md) | the Cheats tab, with the built-in cheats and any your mods add |
| [Menu style](menu-style.md) | the F1 menu in the look of the game's own menus, or its earlier look |
| [Simulated online settings](sim-online/settings.md) | every Online mode setting |

## Playing

| Page | What it covers |
|---|---|
| [Installer](installer.md) | how XCX-Setup builds the game from your own copy |
| [Controls](controls.md) | gamepad, keyboard and mouse, and which button confirms |
| [Command line](command-line.md) | options for `xcx.exe` and XCX-Setup, for launchers and shortcuts |
| [Steam Deck](steam-deck.md) | the best way to set it up on the Deck |
| [Achievements](achievements.md) | earning achievements when you start the game from RecompLauncher |
| [Loading from the menu](menu-load-game.md) | loading a save from the in-game menu, not just the title screen |
| [Crash reports](crash-reports.md) | what to attach to a bug report |
| [Game state in the log](state-log.md) | how the log records where you are in the game, so bugs can be tracked down |

## Making mods

### Lua mods *(experimental)*

Add your own settings, buttons and status text to F1 > Mods with just two text files. Lua mods are tested on Linux; Windows testing is still to come. Start with the
[mod-author guide](mods/README.md).

| Page | What it covers |
|---|---|
| [Settings API](lua-mods.md) | setting up a package, turning it on and adding settings |
| [Actions and provider commands](provider-actions.md) | buttons, status text and talking to a native library |
| [Native providers](native-providers.md) | loading a native library you trust alongside a Lua mod |

### Game-file mods

Mods that add new content to the game: regions, enemies, collectibles and more. Start with
[Making a region mod](making-a-region-mod.md), which walks you through building one from start to finish.

| Page | What it covers |
|---|---|
| [Map regions](regions.md) | adding regions beyond the game's own |
| [Region paint](region-paint.md) | marking which part of Mira, or of land past it, belongs to your region |
| [Map mods in pieces](map-mods.md) | changing the world map without shipping the whole map |
| [Placement files](placement-files.md) | letting several mods place things in the same zone |
| [Custom enemies](mod-enemies.md) | new kinds of enemies, where they spawn and their Enemy Index entries |
| [Enemy Index stages](enemy-index-stages.md) | Enemy Index entries that fill in as you defeat an enemy, as in the original release |
| [Mod state](mod-state.md) | how a mod remembers events, discoveries and collectibles in your save |
| [Collectopedia pictures](collectopedia-pictures.md) | giving each new collectible its own picture |
| [Mod status lines](mod-status.md) | a short line under a mod's row in the Mods tab about the save you have loaded |
| [Mod IDs](mod-ids.md) | how IDs are assigned so mods don't clash |
| [All or nothing](mod-all-or-nothing.md) | a mod used whole or not at all, and only on the game versions it names |
| [Merging data tables](bdat-merge.md) | what happens when several mods change the same game data |
| [File patches](file-patches.md) | changing a game file without shipping a copy of it |
| [Built-in mods](builtin-mods.md) | the mods that come with XCX Recomp, and how to make one |

## How it works

| Page | What it covers |
|---|---|
| [Architecture](architecture.md) | how the Switch game becomes a native PC program |
| [Shaders](shaders.md) | how shaders are translated and prepared before you play |
| [Maxwell and NVN behavior](maxwell.md) | quirks of the Switch GPU that a port has to match |
| [Game data tables](game-data-tables.md) | finding values in the game's data files |
| [Main menu rows](menu-rows.md) | changing what the in-game main menu shows and does |
| [Creator's 8-row list](creator-layout.md) | making room for an eighth row in the creator's category list |
| [Simulated online design](sim-online/design.md) | how simulated online plugs into the game |

## Building and testing

| Page | What it covers |
|---|---|
| [Building from source](building.md) | the tools you need, the steps, quick dev builds and checks |
| [Tester guide](tester-guide.md) | running the build on your own GPU |
| [Test hooks](testing.md) | automated runs that play the game without anyone at the controller |
| [From an idea to a feature](ideas-and-designs.md) | where ideas and the designs of big features live, and how to move one forward |
| [Releases and patches](releasing.md) | version numbers, release branches and how a fix reaches the last release |

## Work in progress

These pages cover experimental features and features in development builds only, so expect them to change.

| Page | What it covers |
|---|---|
| [Beards in the character creator](character-creator-beards.md) | Mustache and Beard rows, with the [facial hair mod](facial-hair-mod.md) (development builds) |
| [Name entry](naming-and-controller-keyboard.md) | typing your character's name with a keyboard or a controller |
| [HUD button styles](input-glyph-styles.md) | button icons that match your controller ([review guide](input-glyph-review.md), [coverage](prompt-coverage.md)) |
| [Lua mod support review](review/lua-mod-support.md) | how the Lua mod work was tested ([release checks](review/release-mod-validation.md), [Windows checks](review/windows-mod-validation.md)) |
