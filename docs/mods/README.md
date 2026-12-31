# Lua mods

You can make a mod with two text files and no compiler. It can have its own settings and buttons on its page in the Mod Catalog (F1 > **Mods** > **Open the Mod Catalog**), react to what happens in the game, and give the player items. Lua mods run on Windows and Linux. The interface is still experimental.

Start with [01 · Start Here](01-start-here.md), which leads you to a small working example.

For a mod of rules, with no Lua, [copy the starter mod](01-start-here.md#start-from-the-starter-mod) and change one thing at a time.

## What a Lua mod can do

In release 0.2.0 and later:

- Add settings, buttons and a line of status text, on the **Settings** tab of its page in the catalog (in 0.2.0 and 0.2.1, under F1 > **Mods**).
- Run code when the game starts, when a player changes one of its settings, and when a player presses one of its buttons.
- Add a shortcut to the game's Online menu that opens the mod's page (in 0.2.0 and 0.2.1, F1 > **Mods**). Only one installed mod can have it at a time.
- Decide what happens when a player picks Create, Join or Friends on the game's own squad screen, in Online mode Co-op or Hybrid. Only one mod can do this at a time, and Lua has no network access, so a co-op mod also needs a native library.

In release 0.3.0 and later, for a mod that sets `api=2` in its `mod.ini`:

- React when an enemy is defeated, a save loads, the party enters another area or New LA, fast travels or is wiped out.
- Give the player items, show a short notice on the field, add records to the [Feats](../mod-logic.md#feats) screen, and set flags of its own that are remembered for each save. A mod with flags lists them in a `mod.json` file, which it has instead of `mod.ini`; `api=2` is the default there.

Releases 0.2.0 and 0.2.1 refuse a mod with `api=2`, so tell your players which build they need. The Online menu shortcut, the squad screen, and the game events and actions need game version 2.0.0.

If you only need to count something, reward it, show a notice or make chests better for a while, release 0.3.0 and later can also do that from rules in a `mod.json` file, with no Lua: see [Mod logic](../mod-logic.md). `examples/mods/kill-chain-rules` is a small one, and `examples/mods/template` is made to be copied.

## What it can't do

Lua can't read or change characters, enemies or their stats, move anything in the world, change quests, or edit the game's save data. It can't run code every frame, and it has no access to files or the network.

## Reference

- [Lua API: packages, settings, game events and limits](../lua-mods.md)
- [Game events, actions and rules](../mod-logic.md)
- [Settings pages with sections, descriptions and translations](../mod-settings.md) (0.3.0 or newer)
- [Buttons and status text](../provider-actions.md)
- [Online menu shortcut](03-menu-registration.md)
- [The game's Online screens](05-native-ui-hooks.md)
- [Compatibility and troubleshooting](04-compatibility.md)
- [Test your mod](06-test-your-mod.md), with a check that finds the mistakes in its files
- [Publish your mod](07-publish-your-mod.md), so players find it in the Mod Catalog
- [Native libraries](../native-providers.md), for a mod that needs compiled code. Try the Lua example first. The player has to turn the library on separately, and you need a build of it for each system.
