# WebAssembly mods

A mod's script, a box it draws on the field and [a page in the game's menu](mod-screens.md) can be written in C, or another language that compiles to plain WebAssembly (`wasm32`). It hears the
[game events](mod-logic.md#events) a Lua mod hears and asks the game for the same things. A mod ships only its `.wasm`, never native code: the game
makes a library of it on the PC it runs on ([how](#on-the-players-pc)).

`mod.json` names the module and says that it needs a game that runs it, so a build that can't run modules leaves the whole mod out (builds before 0.2.0 don't look at `requires`):

```json
{"id": "my-mod", "script": "main.wasm", "requires": ["game-events", "wasm-mods"]}
```

[examples/mods/tally-c](../examples/mods/tally-c) is an example in source, to compile as below: it counts defeats, keeps the count with the save and shows a notice at every tenth.

## A module

In C, with the header `tools/wasm_mod/mod_api.h`:

```c
#include "mod_api.h"

static uint32_t defeats;

void MOD_EXPORT(on_enemy_defeated)(void) {
    if (++defeats % 10 == 0) action_toast("Ten more down");
}
```

```sh
clang --target=wasm32 -O2 -nostdlib -ffreestanding -I tools/wasm_mod -Wl,--no-entry,-z,stack-size=8192,--max-memory=131072 main.c -o main.wasm
```

Run it from a checkout of this repository, of the same version as the game. It takes a `clang` with the WebAssembly target and `wasm-ld`: on Windows the MSYS2 packages
`mingw-w64-ucrt-x86_64-clang` and `mingw-w64-ucrt-x86_64-lld`, on Linux your distribution's `clang` and `lld`. The header is made from
`tools/data/mod_calls.json` by `tools/wasm_mod/make_api.py`.

A script's functions have no arguments and no result, and it has at least one:

| Function | Called |
|---|---|
| `init` | once when the mod starts, and again when it starts anew |
| `on_started` | once, when every mod has started; not when this one starts anew later, so set up in `init` |
| `on_settings_changed` | when a setting of the mod's page ([mod-settings.md](mod-settings.md)) has another value |
| `on_enemy_defeated`, `on_save_loaded`, `on_zone_entered`, `on_fast_traveled`, `on_party_wiped`, `on_zone_moved`, `on_city_entered`, `on_chest_dropped` | for that [game event](mod-logic.md#events); a mod with `on_chest_dropped` names `chest-events` in `"requires"` |

They run on the mod thread, never on the game's. `event_get` reads the event's fields. Actions, flags, values and settings are those of Lua's
api 2 with the same checks and limits ([lua-mods.md](lua-mods.md)). What differs:

- **`saved_version`** of a loaded save is not there yet, and `has("save.loaded.saved_version")` is 0.
- **Answers** ([mod-logic.md](mod-logic.md#answers)) are given by the mod's rules. A module has no call for them yet, and `has("answer.chest-bonus")` is 0.
- **Before the game has started,** in `init` and `on_started`, flags and values read 0 and actions are refused, with a line in the log. Settings are there.
- **Settings.** A choice is its place in the list, from 0, where Lua gets its id: adding a choice before another changes what a number means. A setting
  the page does not have is 0 with a line in the log, not a fault. A number below 0 needs a cast to `int32_t`.
- **Steps.** Each call has 200,000 steps of its own. Other mods take nothing from it, so it never misses an event for their sake.
- **Starting anew.** A module that was stopped in a game event comes back at the next save load, as a Lua mod does, but from the beginning: its
  memory is as in the file and `init` runs again. A Lua mod keeps its values. One stopped in `init`, `on_started` or `on_settings_changed` stays off until
  the game is started again, as in Lua.
- **Author mode** does the same to both (shuffled order, held events, skipped numbers, a new start at each save load), but a module keeps its 200,000 steps.
- Two mods with the same module file can't both run: the second is refused, and its page in the Mod Catalog says so.

## Keeping numbers and sharing bytes

```c
uint32_t best = store_get("best", 0);      // 0: what you get when the save has none
store_set("best", 12);                     // 1: kept, 0: refused
share("chain", &chain, sizeof chain);      // in the script
shared("chain", &chain, sizeof chain);     // in draw: how many bytes came
```

[examples/mods/zone-tally](../examples/mods/zone-tally) uses all four: it counts defeats by zone, keeps the counts with the save and shows them in a box.

- **The store** holds whole numbers from 0 to 4294967295 under names the module makes up, so unlike flags they need no list in `mod.json`. It is written
  when the player saves, beside the save ([mod-state.md](mod-state.md)), and belongs to that save: read it again in `on_save_loaded`, or when you need it.
  A number set is there for the next `store_get`. A save that never had the key gives the second argument, so "never set" and 0 are
  two things.
- While the mod is off, or its folder is gone, what it kept stays in the save. No other mod can read it.
- Without a save in play, as in `init` when the game starts or at the title screen, a get gives its second argument and a set is refused.
- **Shared blocks** are for the parts of a mod, the script, `draw` and the [page](mod-screens.md), which have a memory each. Each gives bytes a name with `share`, and each
  reads them with `shared`. They are never saved, and gone when a save loads, so share again in `on_save_loaded`. Bytes other than the last wake a `draw` that
  returned 0, unless `draw` shared them itself. `share` with 0 bytes frees the name. `show` and `state` are the same for one block of 256 bytes.
- `draw` can share but not use the store: `store_get` or `store_set` there stops it. A page can do both.
- **Limits:** 2,048 keys and 8 blocks of 4,096 bytes a mod; a name has 1 to 48 bytes of a-z, 0-9, `.`, `_`, `-` and `/`. Past them a set or a share gives 0, and the log
  says why, once. A key can't be taken out again, so don't make keys from numbers without an end. A call takes 32 steps, one for each byte of the name and one for every
  64 bytes shared or of the room to read into.

## Drawing

A module that exports `draw` has a box on the field, under the mini-map: a counter, a timer, a chain that is about to end. `mod.json` names it with
`"draw": "main.wasm"`, beside `"script"` or without one, and it may be the same file or another. Its `"requires"` lists `"wasm-draw"`: a build that
runs scripts but can't draw then leaves the mod out instead of running it without its box. [examples/mods/draw-counter](../examples/mods/draw-counter)
counts with [rules](mod-logic.md) and only draws in C:

```c
uint32_t MOD_EXPORT(draw)(uint32_t ms) {
    if (!value("defeated")) return 0;
    box(UNDER_MINIMAP, 112, 30);
    panel(PANEL_DARK, 0, 0, 112, 30, 8);
    text("{label}", 14, 8, 12, 0, 0x7edbe5ff, 0);
    return 1;
}
```

- **When it is called.** Every frame on the field while it returns 1. After 0 the game calls it again when one of the mod's rule values or settings changes, its script
  shows or shares something else, or a save loads, so a box that is not up costs nothing. A mod with rules is first called when their values are there.
- **What it reads.** `value` and `setting` as they were at one moment, `now`, `target` (below), and with `state` the up to 256 bytes its script gave last with `show`, and with `shared` the [blocks](#keeping-numbers-and-sharing-bytes) it shared. The game does not
  wait for a mod's script in the middle of a frame, so drawing and script are two instances of the module with a memory each: a global that a handler sets is not
  set in `draw`. The drawing keeps its globals through a save load, unless it had been stopped. A drawing call in a script stops the script, and an action, `mod_log`,
  `flag` or another call marked "script" in `mod_api.h` stops the drawing.
- **Places** are pixels of a 1280 x 720 picture from the box's top left corner; the game fits them to the window. A box is at most 320 x 180, and what is drawn may
  reach 32 pixels past it. The boxes of several mods lie under each other in the order of the **Load order** tab, as far as the screen has room: 258 pixels in all, 10 of them between two. A box without room is left out, with a line in the log.
- **Texts** are UTF-8 of at most 64 bytes, and `{name}` is the mod's text of that name from `"texts"` in the player's language.
- **Numbers** drawn with the style `NUMERALS`, which a [page](mod-screens.md) does not have, are in the font of the game's own HUD numbers. It is for digits and what stands beside them, such as `+15%`: Latin and
  Cyrillic letters it lacks come from the ordinary font, a text with any other character it lacks (Chinese, Japanese, Korean, arrows) is drawn wholly in the
  ordinary one, and so is every text when the game's file can't be read.
- **The player's target.** `target` is the family of the enemy the player has targeted, on foot or in a Skell, as `event.family` in the rules and `EVENT_FAMILY` in a
  script name it: 0 without a target, and for an enemy the game counts under no family. It is looked up ten times a second. A box can light up for it, but not come up:
  a new target alone does not wake a `draw` that returned 0. [examples/mods/same-kind](../examples/mods/same-kind) counts defeats of one family in a row and lights up while the next one would add to them.
- **What the game leaves out**: a shape with a number that is not one or far outside the box, an unknown style or flag, a text that is not printable, and what comes
  after the frame's shapes painted 8 full boxes. The log says why, once for each reason and mod.
- **Limits.** 10,000 steps and 64 shapes a frame, 16 mods that draw. A `draw` past them, or that traps, is stopped alone: its box is gone until a save loads, the
  mod's script and rules go on. Its page in the Mod Catalog then says that its box is off, as it does for a mod whose drawing can't start, and the log has the reason.
- The box goes where the game's own HUD goes: on the title screen, while a save loads, in menus, shops, scenes, talks and while the Battle Spoils window is up it is away. With "Fit interface
  to widescreen" it follows the mini-map to the edge of a wide picture.

## The builder

```sh
python tools/build_wasm2c.py --cc clang++
python tools/wasm_mod/build_mod.py main.wasm --clang clang --check
python tools/wasm_mod/build_mod.py main.wasm --clang clang --wasm2c build/wasm2c/wasm2c --out built
```

Here `clang` is the one the game is built with ([building.md](building.md)), version 19 or newer. The first line makes `wasm2c`, once. The second is
the first check alone, and quick. The third looks at everything and makes the library. Both print one line of JSON, with the reason when a module is
refused. On Linux the compiler needs `lld` beside it.

1. **The check** (`runtime/wasm_check.c`). Only the calls and functions above, each in its form, and nothing else going in or out. Custom sections are
   dropped. The limits are below.
2. **C.** WABT's `wasm2c`, version 1.0.42 from `deps/wabt`, turns the module into C. `wasm_step_pass` puts the step limit into it: at
   every loop and function, and at bulk memory calls by their size. C in a form it does not know is refused. So are SIMD, threads, exceptions, tail
   calls, 64-bit memory and references as values; what `clang` writes for `wasm32` without being asked for more is taken.
3. **The library.** Clang compiles that C with `tools/wasm_mod/shim.c`, which answers the module's calls through one table
   (`runtime/wasm_mod.h`). The library exports one function, which gives that table.

The game does the same with the same code. Both programs run in a folder that is removed afterwards, with two minutes and 2 GB each, low priority, no window and nothing of the game's
environment or open files (`runtime/platform/tool_run.c`). The result is the library and a note named after the SHA-256 of the `.wasm`, with the
library's own hash and what made it.

## On the player's PC

To try a mod, put `mod.json` and `main.wasm` in `mods/<id>/` in the game's folder, and turn the mod on in the mod catalog.

**When.** The game looks at a mod's `.wasm` when it decides whether the mod is let in: at the start and when it is turned on. One without a library that
fits is made ready on a thread of low priority, one mod after another, in a few seconds. Until then the whole mod is left out, its data too, and its card and
its page in the [Mod Catalog](mod-catalog.md) say that the game is making it ready, and then the mod starts,
without a restart. A mod with a part that only a start of the game reads, such as data tables, is used from the next start instead, and its page says that: coming
in halfway it could have some of its tables and not the others ([lua-mods.md](https://github.com/jmars125/xcx-recomp/blob/master/docs/lua-mods.md) has the list of those parts). After a game
update that changes how libraries are made, all of this happens again.

**With what.** `wasm2c` and Clang from XCX Setup, no others (`runtime/wasm_setup.c`). The game looks where `"setup"` in `xcx-install.json` says (Setup
writes itself there when it builds the game or starts it with Play), then in the
folder above the game, in the game's folder and in `update/`. A Setup without `wasm2c` is too old for this, and the mod's row says so.

**What is kept.** The library and its note are in `mods-built/` beside the game, the newest 100 (and 100 of other users'). A version of the game that makes them another way makes its own, and so does
another compiler of Setup's, while the mod goes on with the library it has. The folder can be deleted at any time.

**When it fails**, the mod is left out and its page says why: what is wrong with the file, that XCX Setup is missing, too old or broken, that the disk is full, or
that `mods-built/` or the folder of the key (below) can't be written to. The game tries again at the next start, when the mod is turned off and on, and when the player presses **Try again** on its page in the Mod Catalog.

**Which libraries load.** Only those this PC made. Each note is signed with a key of 32 random bytes that the game makes with its first library and
keeps in the user's own folder, outside the game's (`runtime/wasm_key.c`): `%LOCALAPPDATA%\XCX Recomp\script-mods.key`, on Linux
`~/.local/share/xcx-recomp/script-mods.key` or under `$XDG_DATA_HOME`. The library's
bytes must match the note too, and the note this version's builder. So a `mods-built/` from another PC does nothing, and there is no point in shipping
one: the game makes its own from the `.wasm`. Users and PCs that share a game folder each have their own notes and libraries in it, side by side. A library in a mod's own folder is never looked at. Without the key, or with a new one, the libraries are
made again. `build_mod.py` signs with the same key, so what it makes on this PC loads on this PC. The key guards against libraries from elsewhere and nothing else.
Whoever can change the game's files, or run a program on the PC, needs no library to do harm: unpack nothing over the game that you don't trust.

| Of a module | At most |
|---|---|
| The file | 1 MB |
| Code | 256 KB, 32 KB a function |
| Memory | 1 MB, with a largest size declared (`--max-memory`) |
| Functions | 1,000, with 1,000 local variables each |
| Function pointers | 1,024 |
| Global variables | 256 |
| Pieces of data | 1,000 |
| Stack of one function, as compiled | 4 KB (large arrays in C are in the module's own memory and don't count) |

## What stops a module

A call into a module has a number of steps, and the limit counts those, not time, so it is the same on every PC. A step is a loop turn or a
function call, one more for every 32 lines of C in it; a call to the game is 32 and its text's length. Past its steps, outside its memory, too
deep, on a trap, when the PC has no memory for it, or when the game refuses what it asks, the call ends with a code and the module does not run again until it is started anew, with its
memory as in the file. It needs no exceptions, guard pages or `longjmp`: each access is checked, and the way out is a few instructions of our own
(`tools/wasm_mod/guard_win.inc`, `guard_linux.inc`).

If the game itself crashes in a module's library all the same, `crash.txt` names the mod ([crash-reports.md](crash-reports.md)).
When that was at the start, or within a minute of play after the mod was turned on or updated, the next start goes back to the
[last setup that worked](mod-catalog/problems.md#if-the-game-crashes-after-you-turn-on-a-mod).
