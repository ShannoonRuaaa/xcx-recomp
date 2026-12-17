# Mod status lines

A part of the game that a mod changes often has something to tell the player about the save they have loaded: how
far a restored system has come in this save, or what turning the mod on would do to it. A status line is the place for
that: one short greyed line under the mod's row in the F1 menu's Mods tab, and again at the top of the mod's pane when
the row is picked.

![A status line under a mod's row](images/mod-status-line.webp)

The line is about the save the game holds. When another save loads, a New Game starts or the mods are switched, the
line goes away until the feature behind it sets a new one, so a line about one save never shows beside another. It is
drawn in the menu language (English, Russian or Simplified Chinese) and follows it when the player changes it.

A line shows only while its mod is on.

## For code that ships with XCX Recomp

The lines come from runtime code: a feature that belongs to a mod (a built-in mod's runtime side, for example) calls
`runtime/mod_status.h`.

```c
#include "mod_status.h"

// a text the feature adds to ui_text.h, in every menu language: "Level %d, %d points to the next"
const int32_t args[2] = {level, points};
mod_status_set("classic-blade", UI_MODS_STATUS_BLADE_LEVEL, args, 2);
mod_status_clear("classic-blade");   // nothing to say any more
```

- **`mod_status_set(mod_id, text, args, nargs)`** sets the mod's line. `mod_id` is the mod's folder name as the Mods
  tab lists it. `text` is a `ui_text.h` id, so the line has a translation in each menu language like every other menu
  text (`tests/menu_text_test.py` fails a menu text that lacks one). `args` are up to four whole numbers: `%d` takes
  them in order, `%1$d` to `%4$d` by place, for a translation that needs them in another order, and `%%` is a percent
  sign. Anything else after a `%` is shown as it is.
- **`mod_status_clear(mod_id)`** takes the line away.
- Both may be called from any thread, but not while holding `mod_state.c`'s lock. Setting a line costs a lock and a
  copy; the menu formats it only while the Mods tab is open.

### When to set it

Set the line each time `mod_state_loads()` (`runtime/mod_state.h`) changes: that number goes up whenever the mod state
is replaced (a save read, a New Game, the mods switched), and a line set under an earlier number no longer shows. At
the title screen (`rt_world_loaded()` is 0) there is no save in play: set `UI_MODS_STATUS_NO_SAVE` ("No save loaded")
or clear the line.

```c
static uint32_t seen = ~0u;
static int seen_world = -1;
uint32_t loads = mod_state_loads();
int world = rt_world_loaded();
if (loads != seen || world != seen_world) {
    seen = loads, seen_world = world;
    if (!world) mod_status_set("my-mod", UI_MODS_STATUS_NO_SAVE, NULL, 0);
    else mod_status_set("my-mod", UI_MODS_MY_LINE, args, 2);
}
```

### Limits

- A line is at most 255 bytes once laid out; a longer one is cut at a whole character. Name a status text's id
  `UI_MODS_STATUS_...`: `tests/menu_text_test.py` then checks that it fits in every language with its numbers at
  their longest.
- 64 mods can have a line at once. When the table is full, a line from an earlier save makes room; with none left, a
  new mod's line is refused and the log says so.
- A mod id longer than 64 bytes, a text id out of range or more than four numbers: the call is refused and logged.

## Lua mods

A Lua mod's `host.ui.status(text)` ([provider actions](provider-actions.md)) is its own line on its settings page,
beside its buttons, and is unchanged. When runtime code also gives a Lua mod a status line, it shows at the top of the
mod's settings page.

