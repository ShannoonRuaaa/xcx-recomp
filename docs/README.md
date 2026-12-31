# XCX Recomp documentation

Everything about XCX Recomp: what it adds to *Xenoblade Chronicles X*, how to set it up, how to make mods for it and
how it works. If you're new, start with the [headline](#headline-features) and [notable](#notable-features) features,
then look through [Settings](#settings) to see what you can change in the F1 menu.

Have an idea, or want to see what's being built next? Start with [From an idea to a feature](ideas-and-designs.md).

<!-- Headline features change how the game plays or bring back what it lost. Notable features are additions the game
     never had that players will notice, short of that. A setting that only tunes an effect or a window goes under
     Settings, a mod of ours under Mods that come with the game.
     Headline and notable entries get a short pitch and link to their own pages. -->

## Headline features

### [Simulated online](sim-online/README.md)

Xenoblade X was built around being online: squads, the Player List, hourly squad tasks and more. The recomp can't
connect to the game's online servers, so on PC all of that would sit empty. Simulated online brings it back to life,
with more parts on the way.

Connect to Server works, and Quick Assignment puts you in a squad of BLADEs, each with their own name, look, class,
gear and habits. They log in and out through the day, get stronger over the weeks and take on the hourly squad task
with you. It all runs on your own computer, with no internet connection, in the game's own menus. It's off by
default: set **Online mode** to **Simulated** on the F1 menu's Game tab to try it (it needs game version 2.0.0).

### Co-op *(alpha)*

Explore Mira with your friends: up to four players meet in one world and fight side by side, each with their own character
and save. Play [with friends on other computers](coop-with-friends.md), at home or over the internet, or with
[two players on one PC](split-screen.md) in split screen (Windows).

It's an early version: try it, and send us a report when something breaks. It works beside simulated online, so you can
play with friends, among the simulated BLADEs, or both.

## Notable features

### [Mod Catalog](mod-catalog.md)

Every mod as a card with a picture, in one window: F1 > Mods > Open the Mod Catalog. Install mods from the community's
library, search them and their settings, and turn them on and off without leaving the game. When a mod needs another one, the
catalog says so and turns on both. Nine mods [come with the game](#mods-that-come-with-the-game).

### [Target Lines](target-lines.md)

In a crowded fight it's hard to tell who's attacking whom. Target Lines draw an arc from each fighter to its target,
colored by side, so you can follow the whole fight at a glance. It's off by default: turn it on in the Mod
Catalog.

### [Kill Chain](kill-chain.md)

Hunt one family of enemies and the chests get better the longer you keep at it. A counter under the minimap shows how many
you have in a row, and breaks apart when something ends the chain. It's off by default: turn it on in the Mod Catalog.

### [Hairstyles](character-creator.md) and [facial hair](character-creator-beards.md) in the character creator

Pick from all 122 hairstyles on any face, for either gender, and from 4 mustaches and 8 beards on any male face. The
original game gives each face its own short list. These are two mods, both off by default: turn on More Hairstyles and
Facial Hair Styles in the Mod Catalog.

## Settings

Each page covers one group of settings in the F1 menu: what each option does and its `xcx.ini` key.

| Page | What it covers |
|---|---|
| [Ultrawide](ultrawide.md) | game resolution, interface proportions and picture shape |
| [World detail](world-detail.md) | how far out grass, objects and crowds appear, and grass that bends as you walk through it |
| [Day and night](day-and-night.md) | how long a day lasts, dawn and dusk, how dark the night gets |
| [Effects](effects.md) | ambient occlusion, bloom, rain on the camera, depth of field, water reflections |
| [Color](color.md) | contrast and saturation for SDR output |
| [Battle results](battle-results.md) | the EXP, the Battle Spoils window and the notices at the end of a fight |
| [Battle music](battle-music.md) | keeping the field music playing through ordinary fights, and the fight's music through Overdrive |
| [Surround sound](surround-sound.md) | stereo or 5.1 speakers |
| [Cheats](cheats.md) | the Cheats tab, with the built-in cheats and any your mods add |
| [In-game updates](in-game-updates.md) | the daily check for a newer release, updating from the game and going back, and What's new after an update |
| [Menu style](menu-style.md) | the F1 menu in the look of the game's own menus, or its earlier look |
| [Discord Rich Presence](discord.md) | "Playing XCX Recomp" in your Discord status, with elapsed play time |
| [Online settings](sim-online/settings.md) | Online mode, Squad activity and the co-op rows |

## Mods that come with the game

All nine are off until you turn them on in the [Mod Catalog](mod-catalog.md) (F1 > Mods > Open the Mod Catalog).

| Mod | What it does |
|---|---|
| [Battle Spoils](battle-spoils.md) | takes a fight's loot without the Battle Spoils window, and lists it in a short panel |
| [Bigger Item Stacks](bigger-item-stacks.md) | lets you hold 255 of an item instead of 99 |
| [Classic: Enemy Index](enemy-index-stages.md) | Enemy Index entries that fill in as you defeat an enemy, as on the Wii U |
| [Facial Hair Styles](character-creator-beards.md) | 4 mustaches and 8 beards on every male face in the character creator |
| [Feats](feats.md) | a record book of what the Achievements don't count, with tiers |
| [Kill Chain](kill-chain.md) | better chests for defeating one family of enemies in a row |
| [More Hairstyles](character-creator.md) | every hairstyle on every face in the character creator |
| [Party AI Positioning](squad-positioning.md) | squad members who walk to a foe's back or side before an art that does more from there |
| [Target Lines](target-lines.md) | an arc from each fighter to its target |

## Playing

| Page | What it covers |
|---|---|
| [Installing a mod](installing-a-mod.md) | installing your first mod in the game step by step, turning it off again, and what to try when it doesn't work |
| [Installing mods in the catalog](mod-catalog/installing.md) | installing, updating and removing mods inside the game, and copying one in by hand |
| [Collections, load order and profiles](mod-catalog/setups.md) | sets of mods turned on in one step, which mod wins where two clash, and keeping whole setups to switch between |
| [When something goes wrong with a mod](mod-catalog/problems.md) | a mod that needs attention, a crash or hang after a change of mods, and starting without mods |
| [Tested systems](tested-systems.md) | what the game needs, the frame rates players get, and how to add yours |
| [Installer](installer.md) | how XCX-Setup builds the game from your own copy |
| [Controls](controls.md) | gamepad, keyboard and mouse, and which button confirms |
| [Co-op with friends](coop-with-friends.md) | two to four computers in one room, at home or over the internet, and what to try when a friend can't join |
| [Split screen](split-screen.md) | two players on one Windows PC: a second game on the bottom half, with its own controller and save |
| [Command line](command-line.md) | options for `xcx.exe` and XCX-Setup, for launchers and shortcuts |
| [Steam Deck](steam-deck.md) | the best way to set it up on the Deck, and using mods there |
| [Achievements](achievements.md) | earning achievements when you start the game from RecompLauncher |
| [Loading from the menu](menu-load-game.md) | loading a save from the F1 menu, not just the title screen |
| [Name entry](naming-and-controller-keyboard.md) | typing your character's name with a keyboard or a controller |
| [Play time](playtime.md) | session and profile totals in Game > Stats |
| [Crash reports](crash-reports.md) | what to attach to a bug report |
| [Game state in the log](state-log.md) | how the log records where you are in the game, so bugs can be tracked down |

## Making mods

### Lua mods *(experimental)*

Add your own settings and buttons to your mod's page, react to what happens in the game and give the player items, with just
two text files. Lua mods run on Windows and Linux; the parts that react to the game need XCX Recomp 0.3.0 or newer. Start with the [mod-author guide](mods/README.md).

| Page | What it covers |
|---|---|
| [Start here](mods/01-start-here.md) | what you need, and a starter mod to copy |
| [Test your mod](mods/06-test-your-mod.md) | a check that finds the mistakes in its files, and where to look when something is wrong |
| [Publish your mod](mods/07-publish-your-mod.md) | get it into the library players install from, and update it there |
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
| [Enemy Index stages](enemy-index-stages.md) | what a mod can set for Enemy Index entries that fill in as you defeat an enemy |
| [mod.json, field by field](mod-json.md) | every key of every file a mod can have, with its limits |
| [Mod catalog cards](mod-catalog-cards.md) | the optional `mod.json` keys that say what your mod is: pitch, pictures, what it needs and clashes with |
| [A mod's page in the catalog](mod-page.md) | what a mod's README, changelog and credits show on its page, and the README's own blocks |
| [Mod state](mod-state.md) | how a mod remembers events, discoveries and collectibles in your save |
| [Party AI Positioning](squad-positioning.md) | squad members who walk to a foe's back or side first, and how a mod adds arts to the list |
| [Answered flags and options](mod-flag-answers.md) | flags a built-in feature answers or hears, and the numbers a mod gives a feature in `mod.json` |
| [Settings pages](mod-settings.md) | a settings page for your mod in the mod catalog, from `mod.json` or Lua: sections, descriptions, translations; conditions in your tables that follow a setting without a restart; variants and table values picked by a setting |
| [Files the game makes for a mod](mod-builds.md) | `"build"` in `mod.json`: files made on the player's PC from their own game, such as the facial hair heads |
| [WebAssembly mods](wasm-mods.md) | a mod's script, or the box it draws on the field, in C or another language that compiles to WebAssembly: its functions, calls and limits, and making it ready |
| [Pages in the game's menu](mod-screens.md) | a full page of your mod that opens from the game's own menu: lists, windows and texts in the game's look, with the controller |
| [Mod logic](mod-logic.md) | game events and actions: a Lua mod that reacts to defeats, loads and areas without slowing the game |
| [Collectopedia pictures](collectopedia-pictures.md) | giving each new collectible its own picture |
| [Mod status lines](mod-status.md) | a short line on a mod's page about the save you have loaded |
| [Mod IDs](mod-ids.md) | how IDs are assigned so mods don't clash |
| [All or nothing](mod-all-or-nothing.md) | a mod used whole or not at all, and only on the game versions it names |
| [Merging data tables](bdat-merge.md) | what happens when several mods change the same game data |
| [File patches](file-patches.md) | changing a game file without shipping a copy of it |
| [Built-in mods](builtin-mods.md) | the mods that come with XCX Recomp, and how to make one |
| [Our own mods as folders](mod-folders.md) | what the folder of a mod of ours holds: page, texts, tutorial, artwork |

## How it works

| Page | What it covers |
|---|---|
| [Architecture](architecture.md) | how the Switch game becomes a native PC program |
| [Shaders](shaders.md) | how shaders are translated and prepared before you play |
| [Maxwell and NVN behavior](maxwell.md) | quirks of the Switch GPU that a port has to match |
| [Game data tables](game-data-tables.md) | finding values in the game's data files |
| [Main menu rows](menu-rows.md) | changing what the in-game main menu shows and does |
| [Tutorials](tutorials.md) | explaining a feature, or a mod of your own, in the game's own tip window |
| [Creator's 8-row list](creator-layout.md) | making room for an eighth row in the creator's category list |
| [Simulated online design](sim-online/design.md) | how simulated online plugs into the game |

## Building and testing

| Page | What it covers |
|---|---|
| [Building from source](building.md) | the tools you need, the steps, quick dev builds and checks |
| [Tester guide](tester-guide.md) | running the build on your own GPU |
| [Test hooks](testing.md) | automated runs that play the game without anyone at the controller |
| [Save generator](save-generator.md) | a test save for the end of any chapter, worked out from your own game files |
| [The Mod Catalog's code](mod-catalog-code.md) | how the catalog is built, and how to add to it |
| [From an idea to a feature](ideas-and-designs.md) | where ideas and the designs of big features live, and how to move one forward |
| [Releases and patches](releasing.md) | version numbers, release branches and how a fix reaches the last release |

## For contributors: button icons and trials

| Page | What it covers |
|---|---|
| [HUD button styles](input-glyph-styles.md) | how the button icons follow your controller ([review guide](input-glyph-review.md), [coverage](prompt-coverage.md)) |
| [Facial hair heads](facial-hair-mod.md) | building the heads of Facial Hair Styles by hand, with other options |
| [Lua mod support review](review/lua-mod-support.md) | how the Lua mod work was tested ([release checks](review/release-mod-validation.md), [Windows checks](review/windows-mod-validation.md)) |
