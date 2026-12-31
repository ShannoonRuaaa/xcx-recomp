# 01 · Start Here

You need a working executable built with Lua mod support, a plain-text editor and a separate installation for testing. Use the bundled `examples/mods/hello` files or copy the complete example in the next guide. Your package and saved preferences have separate folders, so you can update a mod without replacing your profile.

## Pick what you want to make

| I want to… | Go to |
| --- | --- |
| Make a mod without code | [The starter mod](#start-from-the-starter-mod) |
| Run a complete first Lua mod | [02 · First mod](02-first-mod.md) |
| Add settings, actions and status | [02 · First mod](02-first-mod.md#settings-and-actions) and [API reference](../provider-actions.md) |
| React to the game, give items or show a notice (0.3.0 or newer) | [Game events and actions](../lua-mods.md#game-events-and-actions-api2) |
| Request a native Online shortcut | [03 · Menu registration](03-menu-registration.md) |
| Reuse the native Online screens | [05 · Native Online screens](05-native-ui-hooks.md) |
| Check available capabilities or diagnose a rejected package | [04 · Compatibility](04-compatibility.md) |
| Find the mistakes in my mod's files | [06 · Test your mod](06-test-your-mod.md) |
| Share my mod with players | [07 · Publish your mod](07-publish-your-mod.md) |
| Add an optional native library | [Native providers](../native-providers.md) |

## Start from the starter mod

[examples/mods/template](../../examples/mods/template) is a small mod that works: it counts your fast travels and says so. It has a
card, a cover, a README, a changelog, one setting and rules, so you can change one thing at a time. The Mod Catalog (F1 > Mods)
shows the card and the cover, and its page the README and the changelog. It needs release 0.3.0 or newer.

1. Copy the folder into `mods` and name it after your mod, such as `yourname.my-mod`.
2. Write that same name as `"id"` in its `mod.json`. Of two mods with the same id, only one gets its flags and rules.
3. Start the game, or restart it, and turn the mod on in the Mod Catalog (F1 > **Mods** > **Open the Mod Catalog**).
   Its card has the `"name"` from its `mod.json`.
4. See it work: load a save and fast travel. A moment after you arrive, a notice at the left says `Fast travels: 1`.
5. Now make it yours. After each change, [check the files](06-test-your-mod.md#check-the-files), then restart the game: a changed
   `mod.json` counts from the next start.

Keys that start with `x-` are notes to yourself, and the game skips them, except inside `"logic"`. `info.ini` is only for the
[community library](https://github.com/jmars125/xcx-recomp-mods). [mod.json, field by field](https://github.com/jmars125/xcx-recomp/blob/master/docs/mod-json.md)
has every key.

## Lua mods

Follow the first-mod example before adding a native provider. Lua can use only the events and actions in the reference; it is not a general game scripting API. New engine locations or gameplay operations need a separately implemented, version-checked shared adapter.
