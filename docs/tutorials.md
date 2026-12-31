# Tutorials of the recomp's features and of mods

A feature the recomp adds to the game can explain itself the way the game explains its own systems: in the game's tip
window, with pictures and pages, the first time the player meets it. Afterwards it is listed in System > Gameplay Tips
with the game's own tips and can be read again there. `runtime/tutorials.c` does this; the game side (four hooks on
the shown and read marks, one where Gameplay Tips is opened) is `recomp/tutorials.py`, on the 2.0.0 build only.

A mod of your own needs no code of the recomp's for this: see [From any mod](#from-any-mod).

## For a feature

Register the tutorial at boot, or later on the game thread when the feature is turned on, and open it from one of the
feature's hooks on the game thread. Its pictures are registered at boot, before `tutorials_init` runs
(`runtime/boot.c`), which writes them; one registered later is written at once, while the game thread waits:

```c
#include "tutorials.h"

static const Tutorial tip = {
    .owner = "my_feature",          // the mod state owner its marks are kept under; tutorials_add registers it
    .id = "my_feature_intro",       // unique among all features, kept in the mod state: never change it
    .title = "My feature",
    .category = TUTORIAL_MENU,      // the Gameplay Tips tab: Combat, Field, Menu or System
    .npages = 2,
    .page = {{"my_feature_1", "The first page, three lines at most,\nbroken by hand."},
             {NULL, "A page without a picture shows the game's empty frame."}},
    .tr = my_feature_text,          // the text in the game's language (it must stay valid); NULL keeps the English
};

void my_feature_init(void) {        // at boot, before tutorials_init
    tutorials_picture("my_feature_1", my_feature_1_jpg, sizeof my_feature_1_jpg);
    tutorials_add(&tip);
}

// in the feature's hook (here one that returns 1 when it handled the call), when the player first opens its screen:
if (tutorial_first(c, "my_feature_intro")) return 1;   // the window is up; wait until tutorial_showing(c) is 0
```

- **Pages**: up to 8, each a picture and a text. The window doesn't wrap: break the lines by hand, three a page. Keep a
  line under 76 half-width units: the game's own tips reach about 80 in Latin and Japanese text and 76 in Korean and
  Chinese. The game's text tags work, so a button is shown with its tag and follows the player's controller; never
  draw a button into a picture.
- **Pictures**: a baseline JPEG of 704 x 400, registered under a name of its own (`[a-z0-9_]`, 1 to 40 bytes). At boot
  the recomp writes it behind the header the window expects into `<profile>/tutorials/` (again only when the file
  there differs) and serves it in place of a game file. A page whose picture can't be written, or was never
  registered, shows the game's "no image" frame. A picture shows the feature, never words: the text belongs on the
  page, where it is translated.
- **When to open**: at a moment the player chose, such as the first time a screen of the feature opens. The tip window
  stops nothing by itself, so a tutorial that opens in the field has to hold the field while it is up. Don't ask the
  game for another screen while a tip is up: the game holds a screen request until the window closes and drops one
  beyond the next. `tutorial_showing(c)` says when it has closed.
- **Read again**: `tutorial_list_open(c, id)` opens Gameplay Tips on the tutorial's tab with the cursor on it, for a
  "tips" button of the feature's own. It never uses the game's Related Tips tab: the game counts that tab's uses in an
  array by screen number without a bound, so a number of ours would be counted outside it.
- **Limits**: 64 tutorials in all, the mods' included. `tutorials_add` leaves out, with a line in the log, a tutorial whose id is empty,
  taken or longer than 86 bytes, that names another tab than the four, or that lacks a title or a page's text.

## From a mod's folder

A feature that ships as a folder under `mods/` ([mod-folders.md](mod-folders.md)) declares its tutorial in `mod.json`,
with the pictures in `tutorial/` and the texts in `text/`, and compiles none of it in:

```c
void my_feature_init(void) { tutorials_from_mod("my-feature", my_feature_on()); }   // at boot, before tutorials_init
// on the game thread, when the feature comes on later: tutorials_from_mod("my-feature", 1);
```

The first call registers the pictures. The mod's id is the owner of the marks. A page without a
usable picture (a baseline JPEG of 704 x 400, 1 MB at most) shows the "no image" frame, a page without a text is left
out, and each is a line in the log. In the texts a `%` is an ordinary character and the buttons become the game's own
tags (`runtime/tutorials_mod.c`).

## From any mod

Any mod can have a tutorial, with no code of the recomp's. The folder holds the same as above ([mod-folders.md](mod-folders.md#tutorial)):
`"tutorial"` in `mod.json`, baseline JPEGs of 704 x 400 in `tutorial/`, the words in `text/en.json` (and other languages).
[examples/mods/own-tutorial](../examples/mods/own-tutorial) is a whole one, opened by a rule at the first defeat.

```json
{
  "id": "chain-of-kills",
  "requires": ["mod-rules", "mod-tutorials"],
  "tutorial": {
    "tab": "combat",
    "title": "title",
    "pages": [{"picture": "tutorial/1.jpg", "text": "page.1"}]
  },
  "logic": {
    "values": {"chain": {}},
    "rules": [{"on": "enemy.defeated", "do": ["add chain 1"]},
              {"on": "enemy.defeated", "if": ["chain >= 5"], "do": ["tutorial"]}]
  }
}
```

What opens it is one of these:

| From | How |
|---|---|
| rules | the action `tutorial` ([mod-logic.md](mod-logic.md#rules)) |
| Lua | `host.action.tutorial()` ([lua-mods.md](lua-mods.md)) |
| WebAssembly | `action_tutorial()` ([wasm-mods.md](wasm-mods.md)) |
| nothing else | `"opens": "start"` in `"tutorial"`: the first time the mod is on in a save |

- Ask whenever the moment is right, also in a fight, and as often as you like: the window opens once in a save, after the field has been
  the player's for a second and a half (no fight, menu, cutscene or notice). The field stands still while it is up (in co-op only the reader). Two mods that
  ask have their windows one after the other.
- It is in System > Gameplay Tips while the mod is on. With the mod off it neither opens nor is listed; what the player has seen is kept.
- Turning the mod on in play is enough, pictures included. A tutorial that changed under a mod already used in this run shows its new
  pages from the next start, and a save that has seen the old ones doesn't open them by itself; one that couldn't be used is read again when its `mod.json` changes. The same goes for a second folder of the same mod: in one run the first one's
  tutorial counts.
- A mod hosted in the [online mod library](https://github.com/jmars125/xcx-recomp-mods) brings `text/` and `tutorial/` like its other files, when it has a `mod.json` and no `mod.ini`.
- `"id"` isn't used here: the mod's own id is what a save keeps, so never change that.
- In co-op each player sees their own, as with a toast. The enemies move on, for everyone, and a
  fight that takes in the reader lets them go, with the window still up. An enemy's attack counts even if the reader has not drawn a weapon.
- `mod-tutorials` in `"requires"` leaves the mod out on a build without this, with the reason. A mod for which the tutorial is only
  an extra can leave it away if nothing asks for it but a script that checks `host.has('host.action.tutorial')`.

## What the player sees and what is kept

- `tutorial_first` opens a tutorial once per save. With the game's New Tips Screen setting off it opens nothing and
  only lists the tutorial in Gameplay Tips, as the game does with the tips its scripts open. `tutorials = 0` in the
  `[diagnostics]` section of `xcx.ini` (`XCX_TUTORIALS=0`; default 1) does the same, for automated runs that should not
  stop at a window. The value is read each time a tutorial would open.
- The shown and read marks (bit 0 shown, bit 1 read, which clears the red dot in Gameplay Tips) are kept in the
  [mod state](mod-state.md) under the feature's owner, as `tutorial/<id>`, never in the game's save. A save keeps
  loading the same without the recomp's features. While a save is loading nothing opens, because its marks aren't in
  yet. With `XCX_MOD_STATE=0` the marks last until the game is closed, and a mod's own tutorial
  ([above](#from-any-mod)) neither opens nor is listed.
- On a build other than 2.0.0 nothing opens and nothing is listed.

## How it works

The game finds its tip tables (tips, pages, texts) by name in three lists of (name, table) pairs filled at start-up,
and nothing keeps the table's address. The first time the game asks for a tip's marks or opens Gameplay Tips, or a
tutorial opens, the recomp makes a longer copy of each table in its own memory: the game's rows as they are (with any
mod's rows and the game's language), then the tutorials' rows, and points the list at the copy. It does this again
when the game loads a table anew or a feature adds a tutorial later. A copy that was replaced is kept, since a reader
may still hold it, so each remake costs the size of the three tables once. A table laid out other than expected
gives the game its own tables back and turns tutorials off for the run, with a line in the log.

The game's tip rows say where their mark is in the save. The tutorials' rows say none (0, which the game's code reads
as "no mark"), and the hooks on the four functions that get and set the marks answer for them from the mod state.
Answering costs a lookup in the mod state for each of our rows the game asks about; the game's own rows cost a
comparison.
